#include <catch2/catch_test_macros.hpp>

#include <chrono>

#include "auth/session_cookie.hpp"

TEST_CASE("the session cookie is HttpOnly, SameSite=Strict, and rooted at /")
{
	const auto cookie = auth::make_session_cookie("abc123", false);

	CHECK(cookie.name() == auth::session_cookie_name);
	CHECK(cookie.value() == "abc123");
	CHECK(cookie.httpOnly());
	CHECK(cookie.sameSite() == Wt::Http::Cookie::SameSite::Strict);
	// Wt defaults a cookie's path to the deployment path. The gate lives at
	// /members and claim links at /claim/<token>, so anything narrower than
	// "/" would mean signing in on one and being signed out on the other.
	CHECK(cookie.path() == "/");
}

TEST_CASE("the Secure flag follows the connection, it is not hardcoded")
{
	// altinf hardcodes Secure, which silently drops the cookie over plain
	// HTTP — and this project's documented dev loop is http://0.0.0.0:9110
	// with no TLS, so sign-in would simply never work locally.
	CHECK_FALSE(auth::make_session_cookie("abc123", false).secure());
	CHECK(auth::make_session_cookie("abc123", true).secure());
}

TEST_CASE("the session cookie carries the 14-day lifetime")
{
	const auto cookie = auth::make_session_cookie("abc123", true);
	CHECK(cookie.maxAge() == std::chrono::seconds{14 * 24 * 60 * 60});
}

TEST_CASE("the removal cookie matches on name and path")
{
	// A browser only drops a cookie when the removal matches its path. Getting
	// this wrong leaves a signed-out user still carrying a (now dead) token.
	const auto removal = auth::make_removal_cookie();
	CHECK(removal.name() == auth::session_cookie_name);
	CHECK(removal.path() == "/");
}
