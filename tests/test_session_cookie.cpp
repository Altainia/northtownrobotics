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
	const auto removal = auth::make_removal_cookie(false);
	CHECK(removal.name() == auth::session_cookie_name);
	CHECK(removal.path() == "/");
}

TEST_CASE("over HTTPS the session cookie is __Host-, so nothing else can plant one")
{
	// A plain-HTTP response or a sibling subdomain can set a bare-named cookie
	// with a Domain; the browser refuses a __Host- one set without Secure, with
	// a Domain or off path "/". The token carries the sign-in, so a planted one
	// signs the visitor in as the attacker (review #11).
	CHECK(auth::session_cookie_name_for(true) == "__Host-northtown_session");
	CHECK(auth::session_cookie_name_for(false) == "northtown_session");

	const auto cookie = auth::make_session_cookie("abc123", true);
	CHECK(cookie.name() == auth::session_cookie_name_for(true));
	CHECK(cookie.domain().empty());
	CHECK(cookie.path() == "/");
	CHECK(cookie.secure());
	CHECK(auth::make_session_cookie("abc123", false).name() == auth::session_cookie_name_for(false));

	// The removal names the same cookie, and over HTTPS carries Secure, without
	// which the browser ignores a Set-Cookie for a __Host- name.
	const auto removal = auth::make_removal_cookie(true);
	CHECK(removal.name() == auth::session_cookie_name_for(true));
	CHECK(removal.path() == "/");
	CHECK(removal.secure());
	CHECK(removal.domain().empty());
	CHECK_FALSE(auth::make_removal_cookie(false).secure());
}

// ── The browser id (change-password spec, addendum) ─────────────────────────

TEST_CASE("the browser cookie is HttpOnly, SameSite=Lax, rooted at /, and lives 400 days")
{
	const std::string id(64, 'c');
	const auto        cookie = auth::make_browser_cookie(id, false);

	CHECK(cookie.name() == auth::browser_cookie_name);
	CHECK(cookie.name() == "northtown_browser");
	CHECK(cookie.domain().empty());
	CHECK(cookie.value() == id);
	CHECK(cookie.httpOnly());
	CHECK(cookie.sameSite() == Wt::Http::Cookie::SameSite::Lax);
	CHECK(cookie.path() == "/");
	CHECK(cookie.maxAge() == std::chrono::seconds{400LL * 24 * 60 * 60});
	CHECK_FALSE(cookie.secure());
	CHECK(auth::make_browser_cookie(id, true).secure());
}

TEST_CASE("a browser id is exactly 64 lowercase hex characters")
{
	CHECK(auth::is_browser_id(std::string(64, 'a')));
	CHECK(auth::is_browser_id("0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"));
	CHECK_FALSE(auth::is_browser_id(""));
	CHECK_FALSE(auth::is_browser_id(std::string(63, 'a')));
	CHECK_FALSE(auth::is_browser_id(std::string(65, 'a')));
	CHECK_FALSE(auth::is_browser_id(std::string(64, 'A')));
	CHECK_FALSE(auth::is_browser_id(std::string(63, 'a') + "g"));
	CHECK_FALSE(auth::is_browser_id(std::string(63, 'a') + " "));
}

TEST_CASE("a browser id is minted only when the request carries none, or a malformed one")
{
	const std::string kept(64, 'd');
	const auto        carried = auth::browser_id_for(&kept);
	CHECK(carried.id == kept);
	CHECK_FALSE(carried.minted);

	const auto absent = auth::browser_id_for(nullptr);
	CHECK(absent.minted);
	CHECK(auth::is_browser_id(absent.id));

	const std::string malformed = "not-a-browser-id";
	const auto        replaced  = auth::browser_id_for(&malformed);
	CHECK(replaced.minted);
	CHECK(auth::is_browser_id(replaced.id));

	// Random, not a constant.
	CHECK(auth::browser_id_for(nullptr).id != absent.id);
}

TEST_CASE("over HTTPS the browser cookie is __Host- prefixed: Secure, path /, no Domain")
{
	const std::string id(64, 'c');
	const auto        cookie = auth::make_browser_cookie(id, true);

	CHECK(cookie.name() == "__Host-northtown_browser");
	CHECK(cookie.secure());
	CHECK(cookie.path() == "/");
	CHECK(cookie.domain().empty());
	CHECK(cookie.httpOnly());
	CHECK(cookie.sameSite() == Wt::Http::Cookie::SameSite::Lax);
}

TEST_CASE("the browser cookie is read under the name the connection sets")
{
	CHECK(auth::browser_cookie_name_for(true) == "__Host-northtown_browser");
	CHECK(auth::browser_cookie_name_for(false) == "northtown_browser");
	CHECK(auth::browser_cookie_name_for(true) == auth::make_browser_cookie(std::string(64, 'a'), true).name());
	CHECK(auth::browser_cookie_name_for(false) == auth::make_browser_cookie(std::string(64, 'a'), false).name());
}

TEST_CASE("a cross-site arrival on a signed-in path without the cookie is reloaded from the site itself")
{
	// SameSite=Strict keeps the cookie off a navigation another site started
	// (a webmail link to /tasks/42), so the member would see the 404 while
	// signed in. A reload the site itself starts is same-site, and carries it.
	CHECK(auth::needs_same_site_reload(false, "cross-site", "/tasks/42"));
	CHECK(auth::needs_same_site_reload(false, "cross-site", "/admin/inbox"));
	CHECK(auth::needs_same_site_reload(false, "cross-site", "/members"));
}

TEST_CASE("everything else is answered at once, so the reload never repeats and public pages never wait")
{
	// The cookie arrived: nothing was withheld.
	CHECK_FALSE(auth::needs_same_site_reload(true, "cross-site", "/tasks/42"));
	// The reload itself, and every link inside the site, is same-origin; a
	// typed address or a bookmark is "none". Strict withholds nothing there,
	// and this is also what ends the reload after one hop.
	CHECK_FALSE(auth::needs_same_site_reload(false, "same-origin", "/tasks/42"));
	CHECK_FALSE(auth::needs_same_site_reload(false, "same-site", "/tasks/42"));
	CHECK_FALSE(auth::needs_same_site_reload(false, "none", "/tasks/42"));
	// A browser that sends no Sec-Fetch-Site: nothing to go on.
	CHECK_FALSE(auth::needs_same_site_reload(false, "", "/tasks/42"));
	// A public page looks the same either way.
	CHECK_FALSE(auth::needs_same_site_reload(false, "cross-site", "/schedule"));
	CHECK_FALSE(auth::needs_same_site_reload(false, "cross-site", "/claim/abc"));
}

// ── The Google press's nonce (Task 3 fix round 1) ──

TEST_CASE(
  "the Google nonce cookie is HttpOnly, Lax, rooted and lives ten minutes (Wt's redirect timeout), Secure and __Host- on HTTPS")
{
	const auto plain = auth::set_cookie_header(auth::make_google_nonce_cookie("h1", "abc", false));
	CHECK(plain == "northtown_google_h1=abc; Path=/; Max-Age=600; HttpOnly; SameSite=Lax");
	const auto secure = auth::set_cookie_header(auth::make_google_nonce_cookie("h1", "abc", true));
	CHECK(secure == "__Host-northtown_google_h1=abc; Path=/; Max-Age=600; HttpOnly; Secure; SameSite=Lax");
}

TEST_CASE("removing the Google nonce cookie expires it at once")
{
	const auto header = auth::set_cookie_header(auth::make_google_nonce_removal("h1", true));
	CHECK(header ==
	      "__Host-northtown_google_h1=; Path=/; Max-Age=0; Expires=Thu, 01 Jan 1970 00:00:00 GMT; HttpOnly; Secure; "
	      "SameSite=Lax");
}

TEST_CASE("a session cookie's Set-Cookie header carries every attribute it was built with")
{
	const auto header = auth::set_cookie_header(auth::make_session_cookie("tok", true)).value_or("");
	CHECK(header.starts_with("__Host-northtown_session=tok; Path=/; Max-Age="));
	CHECK(header.ends_with("; HttpOnly; Secure; SameSite=Strict"));
	CHECK(header.find("Domain") == std::string::npos);
}

TEST_CASE("the Google notice cookie lives a minute, HttpOnly and Lax")
{
	CHECK(auth::set_cookie_header(auth::make_google_notice_cookie("t", true)) ==
	      "__Host-northtown_google_said=t; Path=/; Max-Age=60; HttpOnly; Secure; SameSite=Lax");
}

TEST_CASE("a cookie whose name or value could break the header is never written")
{
	// The backstop under every cookie this site builds itself (fix round 3):
	// a name that is not an RFC 6265 token, or a value with a control
	// character, whitespace, '"', ',', ';' or '\', gives no header at all.
	for(const std::string name: {std::string{"a\r\nSet-Cookie: evil"}, std::string{"a b"}, std::string{"a;b"},
	                             std::string{"a=b"}, std::string{""}, std::string{"a\"b"}})
	{
		CAPTURE(name);
		CHECK_FALSE(auth::set_cookie_header(Wt::Http::Cookie{name, "v"}).has_value());
	}
	for(const std::string value: {std::string{"v\r\nSet-Cookie: evil=1"}, std::string{"a b"}, std::string{"a;b"},
	                              std::string{"a,b"}, std::string{"a\"b"}, std::string{"a\\b"},
	                              std::string{"a\x7f"
	                                          "b"}})
	{
		CAPTURE(value);
		CHECK_FALSE(auth::set_cookie_header(Wt::Http::Cookie{"name", value}).has_value());
	}
	CHECK(auth::set_cookie_header(Wt::Http::Cookie{"name", "abc-123_~!"}).has_value());
}
