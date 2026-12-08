#include "auth/google_sign_in.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>
#include <Wt/Utils.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLogger.h>
#include <Wt/WServer.h>

#include <cstdlib>
#include <iostream>
#include <string_view>

#include "auth/google_returns.hpp"
#include "auth/session_cookie.hpp"
#include "paths.hpp"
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

	// Wt's GoogleService, with its own redirect resource moved beneath the
	// configured path: google_callback_resource answers the path itself, so
	// a Cancel at Google comes back to the page rather than to Wt's bare 500.
	// Wt deploys its resource at redirectEndpointPath(); the URL Google is
	// sent back to (redirectEndpoint()) is unchanged.
	class google_sign_in::service_type final: public Wt::Auth::GoogleService
	{
	public:
		using Wt::Auth::GoogleService::GoogleService;

		std::string callback_path() const { return Wt::Auth::GoogleService::redirectEndpointPath(); }

		std::string redirectEndpointPath() const override
		{
			return callback_path() + std::string{paths::oauth_wt_suffix};
		}
	};

	bool google_logging_is_quiet()
	{
		auto* const server = Wt::WServer::instance();
		if(server == nullptr)
		{
			return false;
		}
		for(const auto* level: {"debug", "info", "warning", "secure", "error", "fatal"})
		{
			if(server->logger().logging(level, "Auth.OidcService"))
			{
				return false;
			}
		}
		return true;
	}

	google_sign_in::google_sign_in(const std::optional<std::string>& e2e_base):
	    m_service(std::make_unique<service_type>(m_auth))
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

		if(!google_logging_is_quiet())
		{
			std::cerr << "Google sign-in is off: wt_config.xml's log-config must leave out Auth.OidcService "
			             "(\"* -debug -*:Auth.OidcService\"), which logs Google's answer, email and all.\n";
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
		const auto                      path = google->m_service->callback_path();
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

		// Wt's own resource, now beneath the path (service_type), mounted now
		// rather than at the first process. main mounts the site's own
		// google_callback_resource at callback_path() and
		// google_finish_resource at finish_path().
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

	std::string google_sign_in::callback_path() const
	{
		return m_service->callback_path();
	}

	std::string google_sign_in::finish_path() const
	{
		return callback_path() + std::string{paths::oauth_finish_suffix};
	}

	std::unique_ptr<Wt::Auth::OAuthProcess> google_sign_in::start() const
	{
		return m_service->createProcess(m_service->authenticationScope());
	}

	google_attempt::google_attempt(const google_sign_in& google, std::function<void(const google_answer&)> answer):
	  m_process{google.start()}, m_answer{std::move(answer)}, m_finish_path{google.finish_path()}
	{
		auto* const app    = Wt::WApplication::instance();
		const bool  secure = app->environment().urlScheme() == "https";
		// Where a cancel comes back to: this page, in this Wt session.
		m_nonce = google_returns::shared().begin(app->makeAbsoluteUrl(app->url(app->internalPath())));
		// In this press's own response, which only the presser receives.
		app->setCookie(make_google_nonce_cookie(m_nonce, secure));

		// A failed exchange: Wt reports an invalid token and never asks for
		// an identity.
		m_process->authorized().connect([this](const Wt::Auth::OAuthAccessToken& token) {
			if(!token.isValid())
			{
				answer_once({google_answer::kind::failed, {}});
			}
		});
		m_process->authenticated().connect([this](const Wt::Auth::Identity& identity) {
			if(!identity.isValid() || identity.id().empty())
			{
				answer_once({google_answer::kind::failed, {}});
				return;
			}
			answer_once({google_answer::kind::identity, {identity.id(), identity.email()}});
		});
		// The session resuming: a cancel or an error the callback saw, and,
		// without JavaScript, the moment to send the browser to the finish
		// step. Connected before Wt's own resume handler, so it runs first.
		m_resumed = app->unsuspended().connect([this] { resumed(); });
		m_process->startAuthenticate();
	}

	google_attempt::~google_attempt()
	{
		m_resumed.disconnect();
		if(!m_finished)
		{
			google_returns::shared().forget(m_nonce);
		}
	}

	void google_attempt::answer_once(const google_answer& what)
	{
		if(m_answered)
		{
			return;
		}
		m_answered = true;
		m_answer(what);
	}

	void google_attempt::resumed()
	{
		if(m_finish_on_return)
		{
			m_finish_on_return = false;
			Wt::WApplication::instance()->redirect(m_finish_path);
			return;
		}
		if(m_answered)
		{
			return;
		}
		switch(google_returns::shared().outcome_of(m_nonce))
		{
		case google_returns::outcome::cancelled:
			answer_once({google_answer::kind::cancelled, {}});
			return;
		case google_returns::outcome::failed:
			answer_once({google_answer::kind::failed, {}});
			return;
		case google_returns::outcome::waiting:
			// A code is on its way to Wt's process, which answers next.
			return;
		}
	}

	void google_attempt::finish(const session_data& who, std::string landing)
	{
		m_finished = true;
		google_returns::shared().ready(m_nonce, {who, std::move(landing)});
		auto* const app = Wt::WApplication::instance();
		if(app->environment().ajax())
		{
			app->redirect(m_finish_path);
		}
		else
		{
			// Inside Wt's redirect endpoint: its refresh back to the page is
			// already written, so the browser is sent on when it arrives.
			m_finish_on_return = true;
		}
	}

	namespace
	{
		void no_store(Wt::Http::Response& response)
		{
			response.addHeader("Cache-Control", "no-store, private");
			response.addHeader("Referrer-Policy", "no-referrer");
		}

		void oauth_error_page(Wt::Http::Response& response)
		{
			// Wt's own answer, kept word for word: scripts/verify-deployment.sh
			// reads it to know the path reached the app.
			response.setStatus(400);
			response.setMimeType("text/html");
			response.out() << "<html><body><h1>OAuth Authentication error</h1></body></html>";
		}

		std::string cookie_value(const Wt::Http::Request& request, std::string_view name)
		{
			const auto* const value = request.getCookieValue(std::string{name});
			return value == nullptr ? std::string{} : *value;
		}
	} // namespace

	google_callback_resource::google_callback_resource(const google_sign_in& google): m_google{google} {}

	google_callback_resource::~google_callback_resource()
	{
		beingDeleted();
	}

	void google_callback_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
	{
		no_store(response);
		const auto* const state = request.getParameter("state");
		if(state == nullptr)
		{
			oauth_error_page(response);
			return;
		}
		auto onward = m_google.service().decodeState(*state);
		if(onward.empty())
		{
			oauth_error_page(response);
			return;
		}

		if(const auto* const error = request.getParameter("error"))
		{
			// Back to the page that pressed, which says what happened; found
			// by this browser's nonce, so nobody else's page. Without one
			// (the cookie gone), the sign-in page.
			const bool secure = request.urlScheme() == "https";
			const auto how    = *error == "access_denied" ? google_returns::outcome::cancelled
			                                              : google_returns::outcome::failed;
			const auto back =
			  google_returns::shared().come_back(cookie_value(request, google_nonce_cookie_name_for(secure)), how);
			response.setStatus(302);
			response.addHeader("Location", back.value_or(std::string{paths::members_path}));
			return;
		}

		// As Wt's own endpoint does: on to the pressing session's process,
		// which checks the state and exchanges the code.
		onward += onward.find('?') == std::string::npos ? '?' : '&';
		onward += "state=" + Wt::Utils::urlEncode(*state);
		if(const auto* const code = request.getParameter("code"))
		{
			onward += "&code=" + Wt::Utils::urlEncode(*code);
		}
		response.setStatus(302);
		response.addHeader("Location", onward);
	}

	google_finish_resource::google_finish_resource(std::string db_path): m_db_path{std::move(db_path)} {}

	google_finish_resource::~google_finish_resource()
	{
		beingDeleted();
	}

	void google_finish_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
	{
		no_store(response);
		const bool secure = request.urlScheme() == "https";
		const auto nonce  = cookie_value(request, google_nonce_cookie_name_for(secure));
		// The nonce is spent whatever happens next.
		response.addHeader("Set-Cookie", set_cookie_header(make_google_nonce_removal(secure)));

		std::string landing{paths::members_path};
		if(auto taken = google_returns::shared().take(nonce))
		{
			try
			{
				const auto choice = browser_id_for([&]() -> const std::string* {
					const auto* const value = request.getCookieValue(std::string{browser_cookie_name_for(secure)});
					return value;
				}());
				if(choice.minted)
				{
					response.addHeader("Set-Cookie", set_cookie_header(make_browser_cookie(choice.id, secure)));
				}
				taken->who.browser_id = choice.id;
				user_db    users{m_db_path};
				const auto raw = users.create_session_token(taken->who);
				response.addHeader("Set-Cookie", set_cookie_header(make_session_cookie(raw, secure)));
				landing = taken->landing;
			}
			catch(const std::exception& e)
			{
				std::cerr << "auth: a Google sign-in could not be finished: " << e.what() << '\n';
			}
		}
		response.setStatus(302);
		response.addHeader("Location", landing);
	}
} // namespace auth
