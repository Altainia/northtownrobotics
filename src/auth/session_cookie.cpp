#include "session_cookie.hpp"

#include <chrono>

#include "user_db.hpp"

namespace auth
{
	namespace
	{
		// Rooted at "/" rather than Wt's default of the deployment path: the
		// gate is at /members and claim links at /claim/<token>, so anything
		// narrower would sign someone in on one and out on the other.
		constexpr auto cookie_path = "/";
	} // namespace

	Wt::Http::Cookie make_session_cookie(const std::string& raw_token, bool secure)
	{
		Wt::Http::Cookie cookie{std::string{session_cookie_name},
		                        raw_token,
		                        std::chrono::seconds{session_lifetime_days * 24 * 60 * 60}};
		cookie.setPath(cookie_path);
		cookie.setHttpOnly(true);
		// Strict is also what makes CSRF a non-issue for the form posts behind
		// the gate: a cross-site request simply arrives without the cookie.
		cookie.setSameSite(Wt::Http::Cookie::SameSite::Strict);
		cookie.setSecure(secure);
		return cookie;
	}

	Wt::Http::Cookie make_removal_cookie()
	{
		Wt::Http::Cookie cookie{std::string{session_cookie_name}};
		cookie.setPath(cookie_path);
		return cookie;
	}
} // namespace auth
