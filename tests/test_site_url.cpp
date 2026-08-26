#include <catch2/catch_test_macros.hpp>

#include "site_url.hpp"

// The seam this file exists for: NORTHTOWN_SITE_URL used to be read, blank-
// checked and used entirely inside main.cpp, and no test target compiles or
// links main.cpp. Nothing about the value was observable without standing up
// a server, which is why its shape went unchecked for as long as it did.
// site_url::resolve is a pure function over the raw environment string; every
// rule below is a rule about it, not about a running site.

TEST_CASE("an unset site URL falls back to the default, silently")
{
	const auto resolved = site_url::resolve(nullptr);
	CHECK(resolved.value == std::string{site_url::default_value});
	CHECK_FALSE(resolved.warning.has_value());
}

TEST_CASE("a blank site URL counts as unset, not as an empty base")
{
	// Pinned here as well as in main.cpp's history: `export
	// NORTHTOWN_SITE_URL=` used to pass the nullptr check and leave every
	// absolute link a bare path, and a claim QR scanning to /claim/<token>
	// opens nothing at all.
	for(const char* blank: {"", "   ", "\t\n"})
	{
		INFO("blank value: '" << blank << "'");
		const auto resolved = site_url::resolve(blank);
		CHECK(resolved.value == std::string{site_url::default_value});
		CHECK_FALSE(resolved.warning.has_value());
	}
}

TEST_CASE("a well-formed site URL is used as given, with nothing to say")
{
	for(const char* good: {"https://northtownrobotics.com",
	                        "http://localhost:9090",
	                        "https://staging.example.org:8443",
	                        // A reverse proxy may mount the site under a path
	                        // prefix it strips; that is a deployment this
	                        // check must not refuse.
	                        "https://example.org/robotics",
	                        // Schemes are case-insensitive and browsers follow
	                        // them, so this is odd rather than broken.
	                        "HTTPS://northtownrobotics.com"})
	{
		INFO("value: " << good);
		const auto resolved = site_url::resolve(good);
		CHECK(resolved.value == std::string{good});
		CHECK_FALSE(resolved.warning.has_value());
	}
}

TEST_CASE("a site URL with no scheme is reported")
{
	for(const char* bad: {"northtownrobotics.com", "//northtownrobotics.com",
	                       "htp://northtownrobotics.com", "ftp://northtownrobotics.com"})
	{
		INFO("value: " << bad);
		const auto resolved = site_url::resolve(bad);
		REQUIRE(resolved.warning.has_value());
		CHECK(resolved.warning->find("http://") != std::string::npos);
	}
}

TEST_CASE("a site URL with a scheme and no host is reported")
{
	for(const char* bad: {"https://", "http:///claim", "https://?q=1"})
	{
		INFO("value: " << bad);
		const auto resolved = site_url::resolve(bad);
		REQUIRE(resolved.warning.has_value());
		CHECK(resolved.warning->find("host") != std::string::npos);
	}
}

TEST_CASE("a trailing slash is reported")
{
	// The most likely typo of the lot, and it really does break: every link
	// this site builds is site_url + an absolute path, so one trailing slash
	// makes "https://x.org//claim/<token>", whose first path segment is
	// empty and which therefore never reaches the claim dispatch.
	const auto resolved = site_url::resolve("https://northtownrobotics.com/");
	REQUIRE(resolved.warning.has_value());
	CHECK(resolved.warning->find("trailing slash") != std::string::npos);
}

TEST_CASE("a query string or fragment is reported")
{
	for(const char* bad: {"https://northtownrobotics.com?utm=qr", "https://northtownrobotics.com#top"})
	{
		INFO("value: " << bad);
		const auto resolved = site_url::resolve(bad);
		REQUIRE(resolved.warning.has_value());
		CHECK(resolved.warning->find("query") != std::string::npos);
	}
}

TEST_CASE("an authority with no host before the port is reported")
{
	// The probe that found the first version of this check too generous:
	// it asked only whether the authority was empty, so ":8443" counted as
	// a host and this resolved with nothing to say at all -- silently
	// shipping the exact failure the feature exists to catch.
	for(const char* bad: {"https://:8443", "http://:80/robotics", "https://:"})
	{
		INFO("value: " << bad);
		const auto resolved = site_url::resolve(bad);
		REQUIRE(resolved.warning.has_value());
		CHECK(resolved.warning->find("host") != std::string::npos);
	}
}

TEST_CASE("a host containing whitespace is reported")
{
	// "https://north town.org" resolved clean for the same reason. A space
	// inside the authority is never a host; it is a mangled config line.
	const auto resolved = site_url::resolve("https://north town.org");
	REQUIRE(resolved.warning.has_value());
	CHECK(resolved.warning->find("host") != std::string::npos);
}

TEST_CASE("surrounding whitespace is reported")
{
	// A .env file with `NORTHTOWN_SITE_URL = https://x.org` or a trailing
	// space after the value. The value is NOT trimmed -- see the
	// no-repair rule below.
	const auto resolved = site_url::resolve(" https://northtownrobotics.com ");
	REQUIRE(resolved.warning.has_value());
	CHECK(resolved.warning->find("whitespace") != std::string::npos);
}

TEST_CASE("whitespace does not make the rest of the diagnosis lie")
{
	// The shape checks read a TRIMMED copy; only the report and the value
	// use the raw string. Without that, surrounding whitespace corrupted
	// every check after it, in both directions.
	SECTION("a leading space does not fake a missing scheme")
	{
		// Reported "does not begin with http:// or https://" as well, which
		// is false and sends the operator after the wrong mistake.
		const auto resolved = site_url::resolve(" https://northtownrobotics.com");
		REQUIRE(resolved.warning.has_value());
		CHECK(resolved.warning->find("whitespace") != std::string::npos);
		CHECK(resolved.warning->find("http://") == std::string::npos);
	}

	SECTION("a trailing space does not hide a trailing slash")
	{
		// Reported ONLY the whitespace, so the operator fixed one thing,
		// restarted, and met the next -- the exact outcome the joined
		// warning exists to prevent.
		const auto resolved = site_url::resolve("https://northtownrobotics.com/ ");
		REQUIRE(resolved.warning.has_value());
		CHECK(resolved.warning->find("whitespace") != std::string::npos);
		CHECK(resolved.warning->find("trailing slash") != std::string::npos);
	}

	SECTION("the value used and quoted back is still the raw one")
	{
		// No-repair stands: the diagnosis is trimmed, the value is not.
		const auto resolved = site_url::resolve(" https://northtownrobotics.com ");
		CHECK(resolved.value == std::string{" https://northtownrobotics.com "});
		REQUIRE(resolved.warning.has_value());
		CHECK(resolved.warning->find("\" https://northtownrobotics.com \"") != std::string::npos);
	}
}

TEST_CASE("a malformed site URL is still the value the site uses")
{
	// The deliberate call, and the one most worth pinning: a bad shape warns
	// and the site still starts, and it starts with the value AS CONFIGURED.
	// Falling back to the default here would point a misconfigured staging
	// host at the production site -- links that work, sent to the wrong
	// place, which is harder to notice than links that plainly fail.
	const auto resolved = site_url::resolve("https://northtownrobotics.com/");
	CHECK(resolved.value == std::string{"https://northtownrobotics.com/"});
	CHECK(resolved.value != std::string{site_url::default_value});
}

TEST_CASE("every problem with one value is reported at once")
{
	// An operator restarting the server should not have to fix one typo,
	// restart, and discover the next.
	const auto resolved = site_url::resolve("northtownrobotics.com/");
	REQUIRE(resolved.warning.has_value());
	CHECK(resolved.warning->find("http://") != std::string::npos);
	CHECK(resolved.warning->find("trailing slash") != std::string::npos);
}

TEST_CASE("the warning names the variable and quotes the value back")
{
	const auto resolved = site_url::resolve("htp://typo.example");
	REQUIRE(resolved.warning.has_value());
	CHECK(resolved.warning->find("NORTHTOWN_SITE_URL") != std::string::npos);
	CHECK(resolved.warning->find("htp://typo.example") != std::string::npos);
}
