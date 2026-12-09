#pragma once

#include <Wt/Http/Cookie.h>

#include <optional>
#include <string>
#include <string_view>

namespace auth
{
	// `__Host-` over HTTPS, for the reason the browser id below is, and with
	// more at stake: this cookie is the sign-in. A bare name can be planted by
	// a plain-HTTP response or a sibling subdomain with a Domain, which signs
	// the visitor in as whoever planted it, and Sign out (host-only, path "/")
	// could not remove it. Plain HTTP (the dev loop) cannot use the prefix.
	inline constexpr std::string_view session_cookie_name        = "northtown_session";
	inline constexpr std::string_view secure_session_cookie_name = "__Host-northtown_session";

	// The name to set and to read on this connection. Over HTTPS only the
	// prefixed name is read, so a planted bare one is ignored. Inline: the
	// request-gated resources read it without linking the cookie builders.
	constexpr std::string_view session_cookie_name_for(bool secure)
	{
		return secure ? secure_session_cookie_name : session_cookie_name;
	}

	// The cookie carrying a raw session token, named by
	// session_cookie_name_for(secure).
	//
	// `secure` is a parameter rather than a constant on purpose: it comes from
	// WEnvironment::urlScheme(). altinf hardcodes Secure, which means the
	// browser silently drops the cookie over plain HTTP — and this project's
	// documented dev loop has no TLS, so sign-in would never work locally.
	Wt::Http::Cookie make_session_cookie(const std::string& raw_token, bool secure);

	// The matching removal. A browser only drops a cookie when the name AND
	// path match, so this must stay in step with the setter above; over HTTPS
	// it carries Secure, without which a __Host- Set-Cookie is ignored.
	Wt::Http::Cookie make_removal_cookie(bool secure);

	// A Set-Cookie header's value for `cookie`, for a static resource that
	// answers before any Wt session (google_finish_resource): name=value,
	// Path, Max-Age (and an Expires in the past for a removal, Max-Age 0),
	// HttpOnly, Secure and SameSite as set. Never a Domain.
	//
	// Nullopt, and nothing may be written, for a name that is not an RFC 6265
	// token or a value outside its cookie-octets (any control character,
	// whitespace, '"', ',', ';' or '\'): neither Wt::Http::Cookie nor Wt's
	// reply checks them, and a CR LF there splits the response.
	std::optional<std::string> set_cookie_header(const Wt::Http::Cookie& cookie);

	// Whether this first request should be answered with a page that reloads
	// the same address from the site itself. The cookie is Strict, so the
	// browser leaves it off a navigation another site started — a digest's
	// /tasks/42 link opened in webmail — and the member, signed in, would get
	// the 404. A navigation this site's own page starts is same-site and
	// carries it. True only when no session cookie arrived, the browser says
	// the request is cross-site (Sec-Fetch-Site), and the page depends on the
	// sign-in (paths::is_signed_in_path). The reload is same-origin, so it is
	// never answered with a second one; a browser that sends no
	// Sec-Fetch-Site gets the page at once, as before.
	bool needs_same_site_reload(bool session_cookie_sent, std::string_view sec_fetch_site, std::string_view path);

	// ── The browser id (change-password spec, addendum) ──────────────────────
	// It groups one browser's sign-in rows, so a password change keeps them
	// and a Sign out ends them. On its own it signs nobody in and reads
	// nothing. What it does grant: a sign-in made under this id (with the
	// account's password) survives a password change made from this browser,
	// until this browser's next Sign out, which ends every row of the id and
	// mints a new one. A reset or a new claim link ends every sign-in
	// regardless; docs/known-issues.md has the case.
	//
	// The cookie is authoritative: a session's id is the one its initial
	// request carried, or the one it minted, never a token row's.
	//
	// `__Host-` over HTTPS, which makes the browser refuse one set without
	// Secure, with a Domain or off path "/", so neither a plain-HTTP response
	// nor a sibling subdomain can plant a known id. Plain HTTP (the dev loop)
	// cannot use the prefix, so it gets the bare name.
	inline constexpr std::string_view browser_cookie_name        = "northtown_browser";
	inline constexpr std::string_view secure_browser_cookie_name = "__Host-northtown_browser";

	// The name to set and to read on this connection.
	std::string_view browser_cookie_name_for(bool secure);

	// The browser maximum, so the id outlives every sign-in made under it.
	inline constexpr int browser_cookie_lifetime_days = 400;

	// HttpOnly, SameSite=Lax (it must arrive on a link followed from a mail
	// or another site, unlike the session cookie, so a tab opened that way
	// joins this browser), Secure when the connection is, rooted at "/", no
	// Domain; named by browser_cookie_name_for(secure).
	Wt::Http::Cookie make_browser_cookie(const std::string& browser_id, bool secure);

	// A Google press's nonce (auth/google_returns.hpp): HttpOnly,
	// SameSite=Lax, Path=/, 15 minutes, Secure when the connection is; named
	// by google_nonce_cookie_name(handle, secure). And its removal.
	Wt::Http::Cookie make_google_nonce_cookie(std::string_view handle, const std::string& nonce, bool secure);
	Wt::Http::Cookie make_google_nonce_removal(std::string_view handle, bool secure);

	// The finish step's one-shot notice for the landing page (a token for
	// google_returns::told): HttpOnly, SameSite=Lax, Path=/, one minute. And
	// its removal, which the landing page's session sends.
	Wt::Http::Cookie make_google_notice_cookie(const std::string& token, bool secure);
	Wt::Http::Cookie make_google_notice_removal(bool secure);

	// Exactly 64 lowercase hex characters: what random_token_hex mints. A
	// cookie that is anything else is replaced, never trusted.
	bool is_browser_id(std::string_view value);

	struct browser_id_choice
	{
		std::string id;
		// True when `id` is new and must be set as the cookie.
		bool        minted{false};
	};

	// The id a new Wt session uses: the presented cookie's value when it is
	// well-formed, otherwise a freshly minted one. `presented` is
	// WEnvironment::getCookie's answer, null when the request carried none.
	browser_id_choice browser_id_for(const std::string* presented);
} // namespace auth
