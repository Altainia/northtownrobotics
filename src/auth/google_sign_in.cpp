#include "auth/google_sign_in.hpp"

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>

#include <cstdlib>
#include <iostream>
#include <string_view>

#include "text.hpp"

namespace auth
{
	namespace
	{
		std::optional<std::string> blank_as_none(const char* value)
		{
			if(value == nullptr || text::is_blank(value))
			{
				return std::nullopt;
			}
			return std::string{text::trim(std::string_view{value})};
		}

		std::string without_trailing_slashes(std::string base)
		{
			while(!base.empty() && base.back() == '/')
			{
				base.pop_back();
			}
			return base;
		}
	} // namespace

	bool is_local_test_base(std::string_view base)
	{
		std::string_view rest;
		if(base.starts_with("http://"))
		{
			rest = base.substr(7);
		}
		else if(base.starts_with("https://"))
		{
			rest = base.substr(8);
		}
		else
		{
			return false;
		}
		// The authority ends at the path; the host at its port. A user-info
		// part ("localhost@elsewhere") names another host, so any '@' is out.
		const auto authority = rest.substr(0, rest.find('/'));
		if(authority.find('@') != std::string_view::npos)
		{
			return false;
		}
		const auto colon = authority.find(':');
		const auto host  = authority.substr(0, colon);
		if(host != "localhost" && host != "127.0.0.1")
		{
			return false;
		}
		if(colon == std::string_view::npos)
		{
			return true;
		}
		const auto port = authority.substr(colon + 1);
		return !port.empty() && port.size() <= 5 &&
		       port.find_first_not_of("0123456789") == std::string_view::npos;
	}

	google_sign_in::google_sign_in(const std::optional<std::string>& e2e_base):
	    m_service(std::make_unique<Wt::Auth::GoogleService>(m_auth))
	{
		if(e2e_base.has_value())
		{
			const auto base = without_trailing_slashes(*e2e_base);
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

		// Never the address itself on stderr: it is whatever was set, and a
		// production log is the wrong place to repeat it.
		if(e2e_base.has_value() && !is_local_test_base(*e2e_base))
		{
			std::cerr << "Google sign-in is off: " << google_e2e_base_variable
			          << " is set to an address that is not this machine (it must be http://localhost or "
			             "http://127.0.0.1, and only for the e2e suite). Unset it.\n";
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

	std::unique_ptr<Wt::Auth::OAuthProcess> google_sign_in::start() const
	{
		return m_service->createProcess(m_service->authenticationScope());
	}

	namespace
	{
		thread_local bool answering_in_redirect_now = false;
	} // namespace

	google_attempt::google_attempt(const google_sign_in& google, std::function<void(const Wt::Auth::Identity&)> answer):
	  m_process{google.start()}, m_answer{std::move(answer)}
	{
		m_process->authenticated().connect([this](const Wt::Auth::Identity& identity) { returned(identity); });
		m_process->startAuthenticate();
	}

	google_attempt::~google_attempt() = default;

	bool google_attempt::answering_in_redirect()
	{
		return answering_in_redirect_now;
	}

	void google_attempt::returned(const Wt::Auth::Identity& identity)
	{
		auto* const app = Wt::WApplication::instance();
		// Without JavaScript, Wt answers inside its redirect endpoint's
		// request (OAuthProcess::handleToken); see answering_in_redirect.
		const bool in_redirect = app != nullptr && !app->environment().ajax();
		answering_in_redirect_now = in_redirect;
		try
		{
			m_answer(identity);
		}
		catch(...)
		{
			answering_in_redirect_now = false;
			throw;
		}
		answering_in_redirect_now = false;
	}
} // namespace auth
