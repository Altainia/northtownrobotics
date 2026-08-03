#pragma once

#include <Wt/Http/Cookie.h>

#include <string>
#include <string_view>

namespace auth
{
	inline constexpr std::string_view session_cookie_name = "northtown_session";

	// The cookie carrying a raw session token.
	//
	// `secure` is a parameter rather than a constant on purpose: it comes from
	// WEnvironment::urlScheme(). altinf hardcodes Secure, which means the
	// browser silently drops the cookie over plain HTTP — and this project's
	// documented dev loop has no TLS, so sign-in would never work locally.
	Wt::Http::Cookie make_session_cookie(const std::string& raw_token, bool secure);

	// The matching removal. A browser only drops a cookie when the name AND
	// path match, so this must stay in step with the setter above.
	Wt::Http::Cookie make_removal_cookie();
} // namespace auth
