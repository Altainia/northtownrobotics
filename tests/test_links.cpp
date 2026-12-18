#include <catch2/catch_test_macros.hpp>

#include "links.hpp"

namespace
{
	constexpr std::string_view site = "https://northtownrobotics.com";
}

TEST_CASE("http and https links to another host are external", "[links]")
{
	CHECK(links::is_external("https://www.firstinspires.org/", site));
	CHECK(links::is_external("http://www.firstinspires.org", site));
	CHECK(links::is_external("https://en.wikipedia.org/wiki/Robot?x=1#y", site));
}

TEST_CASE("the scheme is case-insensitive", "[links]")
{
	CHECK(links::is_external("HTTP://X.ORG", site));
	CHECK(links::is_external("HtTpS://x.org/a", site));
}

TEST_CASE("a protocol-relative link to another host is external", "[links]")
{
	CHECK(links::is_external("//cdn.x.org/a", site));
}

TEST_CASE("an absolute link to the site's own host is not external", "[links]")
{
	// Review Focus 1: written as an absolute URL, it is still our own page.
	CHECK_FALSE(links::is_external("https://northtownrobotics.com/frc", site));
	CHECK_FALSE(links::is_external("https://northtownrobotics.com", site));
	CHECK_FALSE(links::is_external("http://NorthtownRobotics.com/frc", site));
	CHECK_FALSE(links::is_external("//northtownrobotics.com/frc", site));
	CHECK_FALSE(links::is_external("https://northtownrobotics.com:443/frc", site));
	CHECK_FALSE(links::is_external("https://northtownrobotics.com?x=1", site));
	CHECK_FALSE(links::is_external("https://northtownrobotics.com#top", site));

	// The test server's own origin: a host with a port in NORTHTOWN_SITE_URL.
	CHECK_FALSE(links::is_external("http://localhost:9000/frc", "http://localhost:9000"));
	CHECK(links::is_external("https://northtownrobotics.com/frc", "http://localhost:9000"));
}

TEST_CASE("a subdomain or a look-alike host is a different host", "[links]")
{
	CHECK(links::is_external("https://shop.northtownrobotics.com/", site));
	CHECK(links::is_external("https://northtownrobotics.com.evil.org/", site));
}

TEST_CASE("relative, fragment and non-web links are not external", "[links]")
{
	CHECK_FALSE(links::is_external("/frc", site));
	CHECK_FALSE(links::is_external("frc", site));
	CHECK_FALSE(links::is_external("#top", site));
	CHECK_FALSE(links::is_external("?page=2", site));
	CHECK_FALSE(links::is_external("mailto:a@b.org", site));
	CHECK_FALSE(links::is_external("tel:+1", site));
	CHECK_FALSE(links::is_external("ftp://x.org/", site));
	CHECK_FALSE(links::is_external("", site));
}

TEST_CASE("malformed links are not external", "[links]")
{
	CHECK_FALSE(links::is_external("https://", site));
	CHECK_FALSE(links::is_external("https://:8443/", site));
	CHECK_FALSE(links::is_external("//", site));
	CHECK_FALSE(links::is_external("not a url", site));
	CHECK_FALSE(links::is_external("https://north town.org/", site));
}

TEST_CASE("userinfo before the host does not disguise another host as ours", "[links]")
{
	// A browser takes the host after the last '@'; these all go to evil.org.
	CHECK(links::is_external("https://northtownrobotics.com:pw@evil.org/", site));
	CHECK(links::is_external("https://northtownrobotics.com:443@evil.org/", site));
	CHECK(links::is_external("https://northtownrobotics.com@evil.org/", site));
	CHECK(links::is_external("//northtownrobotics.com:pw@evil.org/", site));
	CHECK(links::is_external("https://a@b:c@evil.org:8443/x", site));

	// And userinfo in front of our own host still lands on our own host.
	CHECK_FALSE(links::is_external("https://someone:pw@northtownrobotics.com/frc", site));
	CHECK_FALSE(links::is_external("https://someone@northtownrobotics.com:443/frc", site));
}

TEST_CASE("extra slashes after the scheme are repaired, as a browser does", "[links]")
{
	CHECK(links::is_external("https:///frc", site));
	CHECK(links::is_external("https:///evil.org", site));
	CHECK(links::is_external("HTTPS:////evil.org", site));
	CHECK(links::is_external("///evil.org", site));
	CHECK(links::is_external("https:\\\\evil.org/", site));
	CHECK(links::is_external("https://evil.org\\@northtownrobotics.com/", site));
	CHECK_FALSE(links::is_external("https:///northtownrobotics.com/frc", site));

	// One slash, or none, is a path, not a host.
	CHECK_FALSE(links::is_external("https:/evil.org", site));
	CHECK_FALSE(links::is_external("/evil.org", site));
	// Nothing after the slashes is still nothing.
	CHECK_FALSE(links::is_external("https:///", site));
}

TEST_CASE("another scheme goes to its host with or without slashes, as a browser does", "[links]")
{
	// WHATWG: a special scheme other than the page's reads its authority
	// whatever slashes follow, so on an https page http:evil.org is
	// http://evil.org/ (review #28). The page's own scheme still needs two.
	CHECK(links::is_external("http:evil.org", site));
	CHECK(links::is_external("http:/evil.org", site));
	CHECK(links::is_external("HTTP:evil.org/x", site));
	CHECK_FALSE(links::is_external("https:evil.org", site));
	CHECK_FALSE(links::is_external("http:northtownrobotics.com/frc", site));
	CHECK(links::is_external("https:evil.org", "http://localhost:9000"));
	CHECK_FALSE(links::is_external("http:evil.org", "http://localhost:9000"));
}

TEST_CASE("a tab or newline inside a link is removed before it is read", "[links]")
{
	CHECK(links::is_external("ht\ttps://evil.org", site));
	CHECK(links::is_external("https://evil\n.org/", site));
	CHECK(links::is_external("\thttps:/\r/evil.org", site));
	CHECK_FALSE(links::is_external("https://north\ttownrobotics.com/frc", site));
}

TEST_CASE("is_own_page: a page of this site, which a person may follow", "[links]")
{
	constexpr std::string_view site = "https://northtownrobotics.com";
	CHECK(links::is_own_page("/tasks/3", site));
	CHECK(links::is_own_page("tasks/3", site));
	CHECK(links::is_own_page("https://northtownrobotics.com/tasks/3", site));
	CHECK(links::is_own_page("HTTPS://northtownrobotics.com/", site));
	CHECK_FALSE(links::is_own_page("https://evil.org/", site));
	CHECK_FALSE(links::is_own_page("#x", site));
	CHECK_FALSE(links::is_own_page("mailto:a@b.c", site));
	CHECK_FALSE(links::is_own_page("tel:123", site));
	CHECK_FALSE(links::is_own_page("javascript:alert(1)", site));
	CHECK_FALSE(links::is_own_page("", site));
	CHECK_FALSE(links::is_own_page("//evil.org/x", site));
}

TEST_CASE("is_web_address: http or https with a host, and nothing else", "[links]")
{
	CHECK(links::is_web_address("https://www.atlastube.com/"));
	CHECK(links::is_web_address("HTTP://example.org/path?q=1"));
	CHECK_FALSE(links::is_web_address("javascript:alert(1)"));
	CHECK_FALSE(links::is_web_address("JavaScript:alert(1)"));
	CHECK_FALSE(links::is_web_address("mailto:team@example.org"));
	CHECK_FALSE(links::is_web_address("data:text/html,hi"));
	CHECK_FALSE(links::is_web_address("acme.com"));
	CHECK_FALSE(links::is_web_address("/sponsors"));
	CHECK_FALSE(links::is_web_address("//acme.com"));
	CHECK_FALSE(links::is_web_address("https://"));
	CHECK_FALSE(links::is_web_address(""));
}

TEST_CASE("website_from keeps a web address, completes a bare domain, refuses the rest", "[links]")
{
	CHECK(links::website_from("https://www.atlastube.com/") == "https://www.atlastube.com/");
	CHECK(links::website_from("  http://example.org  ") == "http://example.org");
	// The usual way people write an address: stored with https://.
	CHECK(links::website_from("acme.com") == "https://acme.com");
	CHECK(links::website_from("www.acme.com/about") == "https://www.acme.com/about");
	// Nothing typed is no website, which is allowed.
	CHECK(links::website_from("   ") == "");
	// Refused: a script, another scheme, a path, a word, a space.
	CHECK_FALSE(links::website_from("javascript:fetch('/x')").has_value());
	CHECK_FALSE(links::website_from("mailto:team@acme.com").has_value());
	CHECK_FALSE(links::website_from("/sponsors").has_value());
	CHECK_FALSE(links::website_from("acme").has_value());
	CHECK_FALSE(links::website_from("acme dot com").has_value());
	CHECK_FALSE(links::website_from("acme.com:evil@x").has_value());
}

TEST_CASE("has_control_or_space finds any byte at or below 0x20, and DEL")
{
	CHECK_FALSE(links::has_control_or_space("https://northtownrobotics.com/frc"));
	CHECK_FALSE(links::has_control_or_space(""));
	CHECK(links::has_control_or_space("https://northtownrobotics.com/a b"));
	CHECK(links::has_control_or_space("https://northtownrobotics.com/\r\nSet-Cookie: x=1"));
	CHECK(links::has_control_or_space(" https://northtownrobotics.com/"));
	CHECK(links::has_control_or_space(std::string{"https://northtownrobotics.com/\x7f"}));
	CHECK(links::has_control_or_space(std::string{"https://northtownrobotics.com/\x01"}));
	CHECK(links::has_control_or_space(std::string{"https://northtownrobotics.com/\t"}));
	// Bytes above DEL (UTF-8) are not control bytes.
	CHECK_FALSE(links::has_control_or_space("https://northtownrobotics.com/caf\xc3\xa9"));
}

TEST_CASE("document links: host_for_display reads the host a browser goes to", "[links]")
{
	CHECK(links::host_for_display("https://frc-manual.firstinspires.org/2027/manual.pdf") ==
	      "frc-manual.firstinspires.org");
	CHECK(links::host_for_display("HTTPS://User:pw@WWW.Example.org:8443/x") == "www.example.org");
	CHECK(links::host_for_display("javascript:alert(1)").empty());
	CHECK(links::host_for_display("/documents").empty());
}
