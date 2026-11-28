#include <catch2/catch_test_macros.hpp>

#include <string>

#include "paths.hpp"
#include "theme.hpp"

TEST_CASE("parse_choice accepts exactly the three lowercase names", "[theme]")
{
	CHECK(theme::parse_choice("dark") == theme::choice::dark);
	CHECK(theme::parse_choice("auto") == theme::choice::auto_);
	CHECK(theme::parse_choice("light") == theme::choice::light);

	for(const char* bad: {"DARK", "dark ", "", "dark;x", " dark", "Light", "purple"})
	{
		INFO("value: '" << bad << "'");
		CHECK_FALSE(theme::parse_choice(bad).has_value());
	}
}

TEST_CASE("from_cookie treats anything unrecognised as Auto", "[theme]")
{
	const std::string junk(4096, 'x');
	for(const std::string raw: {std::string{"DARK"}, std::string{"dark;x"}, std::string{"light "}, junk, std::string{}})
	{
		CHECK(theme::from_cookie(&raw) == theme::choice::auto_);
	}
	CHECK(theme::from_cookie(nullptr) == theme::choice::auto_);

	const std::string dark{"dark"};
	const std::string light{"light"};
	CHECK(theme::from_cookie(&dark) == theme::choice::dark);
	CHECK(theme::from_cookie(&light) == theme::choice::light);
}

TEST_CASE("attribute_value is empty for Auto", "[theme]")
{
	CHECK(theme::attribute_value(theme::choice::dark) == "dark");
	CHECK(theme::attribute_value(theme::choice::light) == "light");
	CHECK(theme::attribute_value(theme::choice::auto_).empty());
}

TEST_CASE("safe_return keeps paths on this site", "[theme]")
{
	for(const char* ok: {"/", "/tasks", "/robots/ritter-critter-2022", "/admin/accounts/role/coach/find/e2e-acct-"})
	{
		INFO("value: " << ok);
		CHECK(theme::safe_return(ok) == ok);
	}
}

// The return is the internal path the switch was pressed on, and a '?', '#',
// '%', '\', a space or a letter outside ASCII in it is part of the path: each
// segment goes back encoded, as history_path.js writes the address bar.
// Written raw, "/admin/accounts/find/O?Brien" came back as a search for "O".
TEST_CASE("safe_return encodes what a path may hold", "[theme]")
{
	CHECK(theme::safe_return("/admin/accounts/find/O?Brien") == "/admin/accounts/find/O%3FBrien");
	CHECK(theme::safe_return("/admin/accounts/find/a#b") == "/admin/accounts/find/a%23b");
	CHECK(theme::safe_return("/admin/accounts/find/100%") == "/admin/accounts/find/100%25");
	CHECK(theme::safe_return("/admin/accounts/find/a\\b") == "/admin/accounts/find/a%5Cb");
	CHECK(theme::safe_return("/admin/accounts/find/Ann Lee") == "/admin/accounts/find/Ann%20Lee");
	CHECK(theme::safe_return("/admin/accounts/find/Zo\xc3\xab") == "/admin/accounts/find/Zo%C3%AB");
	CHECK(theme::safe_return("/tasks?filter=mine&x=1") == "/tasks%3Ffilter%3Dmine%26x%3D1");
	// A CR or LF is encoded, so it can never split the Location header.
	const auto split = theme::safe_return("/a\r\nSet-Cookie: x=1");
	CHECK(split == "/a%0D%0ASet-Cookie%3A%20x%3D1");
}

TEST_CASE("safe_return turns everything off the site into the home page", "[theme]")
{
	for(const char* bad: {"",
	                      "//evil.org",
	                      "/\\evil.org",
	                      "/%5Cevil.org",
	                      "/%2F%2Fevil.org",
	                      "/%2f/evil.org",
	                      "https://evil.org",
	                      "http:/evil.org",
	                      "evil.org",
	                      "/a://b",
	                      "/%3A%2F%2Fx"})
	{
		INFO("value: " << bad);
		CHECK(theme::safe_return(bad) == "/");
	}
}

TEST_CASE("the theme prefix is claimed, so no page can take the slug", "[theme]")
{
	CHECK(paths::theme_prefix == "/theme/");
	bool found = false;
	for(const auto claimed: paths::claimed_prefixes)
	{
		found = found || claimed == paths::theme_prefix;
	}
	CHECK(found);
	CHECK(paths::reserved_slugs().contains("theme"));
}
