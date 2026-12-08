#include "auth/google_sign_in.hpp"

#include <Wt/Auth/OidcService.h>
#include <Wt/Json/Object.h>
#include <Wt/Json/Parser.h>
#include <Wt/Json/Value.h>
#include <Wt/Utils.h>

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <string_view>

#include "text.hpp"

namespace auth
{
	namespace
	{
		// Every process the service makes is one of these, so
		// authorization_request can read what it will send. A fresh one adds
		// Google's "sign in again" parameters to the authorization request:
		// prompt=login makes Google ask for the password even with a Google
		// session in the browser, and max_age=0 makes it report auth_time,
		// which the proof then checks is recent.
		class google_process final: public Wt::Auth::OidcProcess
		{
		public:
			google_process(const Wt::Auth::OidcService& service, const std::string& scope, bool fresh):
			    Wt::Auth::OidcProcess(service, scope),
			    m_fresh(fresh)
			{
			}

			std::string request() const { return authorizationEndpoint(); }

		protected:
			// Called by Wt when it builds the authorization URL in
			// startAuthorize() (the redirect flow), after construction.
			std::string authorizationEndpoint() const override
			{
				auto url = Wt::Auth::OidcProcess::authorizationEndpoint();
				if(m_fresh)
				{
					url += url.find('?') == std::string::npos ? '?' : '&';
					url += "prompt=login&max_age=0";
				}
				return url;
			}

		private:
			bool m_fresh;
		};

		// A JWT segment is base64url without padding (RFC 7515 §2). Wt's
		// decoder reads only the base64 alphabet and skips anything else, so
		// the segment is checked and translated first: a character outside
		// base64url is a malformed token, never a skipped one.
		std::optional<std::string> decode_base64url(std::string_view segment)
		{
			if(segment.empty() || segment.size() % 4 == 1)
			{
				return std::nullopt;
			}
			std::string translated;
			translated.reserve(segment.size() + 3);
			for(const char c: segment)
			{
				const bool alnum = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
				if(alnum)
				{
					translated += c;
				}
				else if(c == '-')
				{
					translated += '+';
				}
				else if(c == '_')
				{
					translated += '/';
				}
				else
				{
					return std::nullopt;
				}
			}
			while(translated.size() % 4 != 0)
			{
				translated += '=';
			}
			return Wt::Utils::base64Decode(translated);
		}

		std::optional<std::string> blank_as_none(const char* value)
		{
			if(value == nullptr || text::is_blank(value))
			{
				return std::nullopt;
			}
			return std::string{text::trim(std::string_view{value})};
		}
	} // namespace

	google_sign_in::google_sign_in(const std::optional<std::string>& e2e_base):
	    m_service(std::make_unique<Wt::Auth::GoogleService>(m_auth))
	{
		if(e2e_base.has_value())
		{
			auto base = *e2e_base;
			while(!base.empty() && base.back() == '/')
			{
				base.pop_back();
			}
			m_service->setAuthEndpoint(base + "/authorize");
			m_service->setTokenEndpoint(base + "/token");
			m_service->setUserInfoEndpoint(base + "/userinfo");
		}
	}

	google_sign_in::~google_sign_in() = default;

	std::unique_ptr<google_sign_in> google_sign_in::from_config(std::optional<std::string> e2e_base)
	{
		if(!Wt::Auth::GoogleService::configured())
		{
			std::cerr << "Google sign-in is off: wt_config.xml does not set all of google-oauth2-client-id, "
			             "google-oauth2-client-secret and google-oauth2-redirect-endpoint.\n";
			return nullptr;
		}

		// Wt deploys its OAuth callback as a static resource at the redirect
		// endpoint's path. Empty or "/" collides with the application itself
		// ("a static resource was already deployed on path '/'") and every
		// Google sign-in would crash its session, so Google stays off instead
		// (altinf's startup guard).
		std::unique_ptr<google_sign_in> google{new google_sign_in{e2e_base}};
		const auto                      path = google->m_service->redirectEndpointPath();
		if(path.empty() || path == "/")
		{
			std::cerr << "Google sign-in is off: google-oauth2-redirect-endpoint must name a path of its own "
			             "(https://<host>/oauth2callback), not the site's root. Got path '"
			          << path << "'.\n";
			return nullptr;
		}

		if(e2e_base.has_value())
		{
			std::cerr << "auth: " << google_e2e_base_variable
			          << " is set: Google endpoints overridden (test-only; must not be set in production)\n";
		}

		// Mount the callback now rather than at the first process, so the
		// path answers (Wt's own 400 without a state) from the first request
		// and scripts/verify-deployment.sh can see it reach the app.
		google->m_service->configureRedirectEndpoint();
		return google;
	}

	std::unique_ptr<google_sign_in> google_sign_in::from_config()
	{
		return from_config(blank_as_none(std::getenv(std::string{google_e2e_base_variable}.c_str())));
	}

	const Wt::Auth::OAuthService& google_sign_in::service() const
	{
		return *m_service;
	}

	std::unique_ptr<Wt::Auth::OAuthProcess> google_sign_in::start(bool fresh) const
	{
		return std::make_unique<google_process>(*m_service, m_service->authenticationScope(), fresh);
	}

	std::string google_sign_in::authorization_request(const Wt::Auth::OAuthProcess& process)
	{
		const auto* ours = dynamic_cast<const google_process*>(&process);
		return ours == nullptr ? std::string{} : ours->request();
	}

	std::optional<std::chrono::sys_seconds> google_sign_in::auth_time_of(const Wt::Auth::OAuthAccessToken& token)
	{
		const std::string_view id_token = token.idToken();
		const auto             first    = id_token.find('.');
		if(first == std::string_view::npos)
		{
			return std::nullopt;
		}
		const auto second = id_token.find('.', first + 1);
		if(second == std::string_view::npos || id_token.find('.', second + 1) != std::string_view::npos)
		{
			return std::nullopt;
		}

		const auto payload = decode_base64url(id_token.substr(first + 1, second - first - 1));
		if(!payload.has_value())
		{
			return std::nullopt;
		}

		Wt::Json::Object     claims;
		Wt::Json::ParseError error;
		try
		{
			if(!Wt::Json::parse(*payload, claims, error))
			{
				return std::nullopt;
			}
		}
		catch(const std::exception&)
		{
			// A payload that is valid JSON but not an object.
			return std::nullopt;
		}

		const auto& claim = claims.get("auth_time");
		if(claim.type() != Wt::Json::Type::Number)
		{
			return std::nullopt;
		}
		const double seconds = claim;
		if(!std::isfinite(seconds) || seconds < 0 || seconds > 1e12)
		{
			return std::nullopt;
		}
		return std::chrono::sys_seconds{std::chrono::seconds{static_cast<long long>(seconds)}};
	}
} // namespace auth
