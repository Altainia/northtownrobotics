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
