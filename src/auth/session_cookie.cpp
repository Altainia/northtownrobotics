#include "session_cookie.hpp"

#include <algorithm>
#include <chrono>

#include "auth/google_returns.hpp"
#include "auth/random_token.hpp"
#include "paths.hpp"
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
		// No setDomain, ever: the __Host- prefix requires its absence.
		Wt::Http::Cookie cookie{std::string{session_cookie_name_for(secure)},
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

	std::string_view browser_cookie_name_for(bool secure)
	{
		return secure ? secure_browser_cookie_name : browser_cookie_name;
	}

	Wt::Http::Cookie make_browser_cookie(const std::string& browser_id, bool secure)
	{
		// No setDomain, ever: the __Host- prefix requires its absence.
		Wt::Http::Cookie cookie{std::string{browser_cookie_name_for(secure)},
		                        browser_id,
		                        std::chrono::seconds{browser_cookie_lifetime_days * 24LL * 60 * 60}};
		cookie.setPath(cookie_path);
		cookie.setHttpOnly(true);
		cookie.setSameSite(Wt::Http::Cookie::SameSite::Lax);
		cookie.setSecure(secure);
		return cookie;
	}

	bool is_browser_id(std::string_view value)
	{
		return value.size() == 64 && std::ranges::all_of(value, [](char c) {
			       return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
		       });
	}

	browser_id_choice browser_id_for(const std::string* presented)
	{
		if(presented != nullptr && is_browser_id(*presented))
		{
			return browser_id_choice{*presented, false};
		}
		return browser_id_choice{random_token_hex(), true};
	}

	bool needs_same_site_reload(bool session_cookie_sent, std::string_view sec_fetch_site, std::string_view path)
	{
		return !session_cookie_sent && sec_fetch_site == "cross-site" && paths::is_signed_in_path(path);
	}

	Wt::Http::Cookie make_removal_cookie(bool secure)
	{
		Wt::Http::Cookie cookie{std::string{session_cookie_name_for(secure)}};
		cookie.setPath(cookie_path);
		cookie.setSecure(secure);
		return cookie;
	}

	namespace
	{
		Wt::Http::Cookie lax_cookie(std::string name, const std::string& value, std::chrono::seconds max_age,
		                            bool secure)
		{
			Wt::Http::Cookie cookie{std::move(name), value, max_age};
			cookie.setPath(cookie_path);
			cookie.setHttpOnly(true);
			// Lax: it must come back on the top-level navigation from Google.
			cookie.setSameSite(Wt::Http::Cookie::SameSite::Lax);
			cookie.setSecure(secure);
			return cookie;
		}
	} // namespace

	Wt::Http::Cookie make_google_nonce_cookie(std::string_view handle, const std::string& nonce, bool secure)
	{
		return lax_cookie(google_nonce_cookie_name(handle, secure), nonce,
		                  std::chrono::duration_cast<std::chrono::seconds>(google_returns::lifetime), secure);
	}

	Wt::Http::Cookie make_google_nonce_removal(std::string_view handle, bool secure)
	{
		return lax_cookie(google_nonce_cookie_name(handle, secure), std::string{}, std::chrono::seconds{0}, secure);
	}

	Wt::Http::Cookie make_google_notice_cookie(const std::string& token, bool secure)
	{
		return lax_cookie(std::string{google_notice_cookie_name_for(secure)}, token, std::chrono::seconds{60}, secure);
	}

	Wt::Http::Cookie make_google_notice_removal(bool secure)
	{
		return lax_cookie(std::string{google_notice_cookie_name_for(secure)}, std::string{}, std::chrono::seconds{0},
		                  secure);
	}

	namespace
	{
		// RFC 6265's token (RFC 2616's): visible ASCII less separators.
		bool is_token(std::string_view name)
		{
			constexpr std::string_view separators = "()<>@,;:\\\"/[]?={} \t";
			return !name.empty() && std::ranges::all_of(name, [&](char c) {
				const auto u = static_cast<unsigned char>(c);
				return u > 0x20 && u < 0x7f && separators.find(c) == std::string_view::npos;
			});
		}

		// RFC 6265's cookie-octets: visible ASCII less '"', ',', ';' and '\'.
		bool is_cookie_value(std::string_view value)
		{
			return std::ranges::all_of(value, [](char c) {
				const auto u = static_cast<unsigned char>(c);
				return u > 0x20 && u < 0x7f && c != '"' && c != ',' && c != ';' && c != '\\';
			});
		}
	} // namespace

	std::optional<std::string> set_cookie_header(const Wt::Http::Cookie& cookie)
	{
		if(!is_token(cookie.name()) || !is_cookie_value(cookie.value()) || !is_cookie_value(cookie.path()))
		{
			return std::nullopt;
		}
		std::string header = cookie.name() + "=" + cookie.value();
		header += "; Path=" + (cookie.path().empty() ? std::string{"/"} : cookie.path());
		const auto max_age = cookie.maxAge().count();
		if(max_age >= 0)
		{
			header += "; Max-Age=" + std::to_string(max_age);
			if(max_age == 0)
			{
				header += "; Expires=Thu, 01 Jan 1970 00:00:00 GMT";
			}
		}
		if(cookie.httpOnly())
		{
			header += "; HttpOnly";
		}
		if(cookie.secure())
		{
			header += "; Secure";
		}
		switch(cookie.sameSite())
		{
		case Wt::Http::Cookie::SameSite::Strict:
			header += "; SameSite=Strict";
			break;
		case Wt::Http::Cookie::SameSite::Lax:
			header += "; SameSite=Lax";
			break;
		case Wt::Http::Cookie::SameSite::None:
			header += "; SameSite=None";
			break;
		}
		return header;
	}
} // namespace auth
