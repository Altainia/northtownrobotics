#include "auth/google_sign_in.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>
#include <Wt/Utils.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLogger.h>
#include <Wt/WServer.h>

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>

#include "auth/google_returns.hpp"
#include "auth/session_cookie.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "theme.hpp"
#include "db/shared_connection.hpp"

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

	std::string google_error_code(std::string_view error_key)
	{
		constexpr std::string_view prefix = "Wt.Auth.OAuthService.";
		if(error_key.starts_with(prefix))
		{
			error_key.remove_prefix(prefix.size());
		}
		const auto allowed = [](char c) {
			return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
		};
		if(error_key.empty() || error_key.size() > 40 || !std::ranges::all_of(error_key, allowed))
		{
			return "unknown";
		}
		return std::string{error_key};
	}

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
		return !port.empty() && port.size() <= 5 && port.find_first_not_of("0123456789") == std::string_view::npos;
	}

	// Wt's GoogleService, with its own redirect resource moved beneath the
	// configured path: google_callback_resource answers the path itself, so
	// a Cancel at Google comes back to the page rather than to Wt's bare 500.
	// Wt deploys its resource at redirectEndpointPath(); the URL Google is
	// sent back to (redirectEndpoint()) is unchanged.
	namespace
	{
		// While a press builds its process, where the process's OAuth state
		// URL goes (service_type::encodeState): the process makes its state
		// in its constructor, on this thread, and keeps it private.
		thread_local std::string* capturing_state_url = nullptr;
	} // namespace

	class google_sign_in::service_type final: public Wt::Auth::GoogleService
	{
	public:
		using Wt::Auth::GoogleService::GoogleService;

		std::string encodeState(const std::string& url) const override
		{
			if(capturing_state_url != nullptr)
			{
				*capturing_state_url = url;
			}
			return Wt::Auth::GoogleService::encodeState(url);
		}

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
		// Wt's HTTP client logs every response body at debug, the token
		// exchange's ID token among them.
		return !server->logger().logging("debug", "Http.Client");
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
			std::cerr << "Google sign-in is off: wt_config.xml's log-config must leave out Auth.OidcService and "
			             "Http.Client's debug (\"* -debug -*:Auth.OidcService\"), which log Google's answer, email "
			             "and all.\n";
			return nullptr;
		}

		// Never the address itself on stderr: it is whatever was set, and a
		// production log is the wrong place to repeat it.
		if(e2e_base.has_value() && !is_local_test_base(*e2e_base))
		{
			std::cerr << "Google sign-in is off: " << google_e2e_base_variable
			          << " is set to an address that is not this machine (it must be http:// or https:// "
			             "localhost or 127.0.0.1, any port, and only for the e2e suite). Unset it.\n";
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
		// ...and taken off the server again at once (the final review's M1).
		// Wt insists on deploying it (every authorize address it builds
		// calls configureRedirectEndpoint, which deploys once and remembers
		// it), but it forwards any state and code to the session the state
		// names with no nonce check: a second, ungated door beside
		// google_callback_resource's. With its entry point gone, a request
		// for that path reaches google_callback_resource as extra path,
		// which answers 404.
		if(auto* const server = Wt::WServer::instance())
		{
			server->removeEntryPoint(google->m_service->redirectEndpointPath());
		}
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

	google_attempt::google_attempt(const google_sign_in& google, std::function<void(const google_answer&)> answer,
	                               std::string browser):
	  m_answer{std::move(answer)}
	{
		auto* const app    = Wt::WApplication::instance();
		const bool  secure = app->environment().urlScheme() == "https";
		std::string state_url;
		capturing_state_url = &state_url;
		m_process           = google.start();
		capturing_state_url = nullptr;
		// Where a cancel comes back to: this page, in this Wt session; and the
		// address this process's OAuth state decodes to, so a callback acts
		// only on this press.
		const auto press = google_returns::shared().begin(app->makeAbsoluteUrl(app->url(app->internalPath())),
		                                                  std::move(state_url), std::move(browser));
		m_handle         = press.handle;
		m_finish_url     = google.finish_path() + "?press=" + m_handle;
		// In this press's own response, which only the presser receives.
		app->setCookie(make_google_nonce_cookie(m_handle, press.nonce, secure));

		// A failed exchange: Wt reports an invalid token and never asks for
		// an identity.
		m_process->authorized().connect([this](const Wt::Auth::OAuthAccessToken& token) {
			if(!token.isValid())
			{
				// Google's error code only (invalid_client: the client id or
				// secret in wt_config.xml is wrong), never its answer: Wt logs
				// nothing when Google refuses the exchange.
				std::cerr << "auth: Google refused the sign-in's token exchange: "
				          << google_error_code(m_process->error().key()) << '\n';
				answer_once({google_answer::kind::failed, {}});
			}
		});
		m_process->authenticated().connect([this](const Wt::Auth::Identity& identity) {
			if(!identity.isValid() || identity.id().empty())
			{
				std::cerr << "auth: Google answered a sign-in with no identity: "
				          << google_error_code(m_process->error().key()) << '\n';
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
			google_returns::shared().forget(m_handle);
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
			Wt::WApplication::instance()->redirect(m_finish_url);
			return;
		}
		if(m_answered)
		{
			return;
		}
		switch(google_returns::shared().outcome_of(m_handle))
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

	void google_attempt::finish(const session_data& who, const google_identity& identity, long long event_baseline,
	                            std::string landing, bool claimed, tab_return kept)
	{
		m_finished = true;
		google_returns::shared().ready(
		  m_handle, {identity, who.user_id, event_baseline, std::move(landing), claimed, std::move(kept)});
		auto* const app = Wt::WApplication::instance();
		if(app->environment().ajax())
		{
			app->redirect(m_finish_url);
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
		constexpr std::string_view oauth_error_body = "<html><body><h1>OAuth Authentication error</h1></body></html>";

		google_http_answer oauth_error()
		{
			// Wt's own answer, kept word for word: scripts/verify-deployment.sh
			// reads it to know the path reached the app.
			return {400, {}, {}, std::string{oauth_error_body}};
		}

		// The auth_event kinds that end or narrow a sign-in made since: the
		// finish step refuses a waiting sign-in after any of them.
		bool ends_a_waiting_sign_in(std::string_view event)
		{
			return event == "role_changed" || event == "password_changed" || event == "password_removed" ||
			       event == "google_unlinked" || event == "google_linked" || event == "claimed" ||
			       event == "claim_reissued" || event == "deleted";
		}

		std::string url_encode(const std::string& value)
		{
			return Wt::Utils::urlEncode(value);
		}

		void write_answer(const google_http_answer& answer, Wt::Http::Response& response)
		{
			response.addHeader("Cache-Control", "no-store, private");
			response.addHeader("Referrer-Policy", "no-referrer");
			for(const auto& cookie: answer.set_cookies)
			{
				response.addHeader("Set-Cookie", cookie);
			}
			response.setStatus(answer.status);
			if(!answer.location.empty())
			{
				response.addHeader("Location", answer.location);
			}
			if(!answer.body.empty())
			{
				response.setMimeType("text/html");
				response.out() << answer.body;
			}
		}

		// A cookie this site built, written only when set_cookie_header
		// accepts it.
		void add_cookie(google_http_answer& answer, const Wt::Http::Cookie& cookie)
		{
			if(auto header = set_cookie_header(cookie))
			{
				answer.set_cookies.push_back(std::move(*header));
				return;
			}
			// Its name only: the value is a nonce or a sign-in token.
			std::cerr << refused_cookie_note(cookie) << '\n';
		}

		cookie_lookup cookies_of(const Wt::Http::Request& request)
		{
			return [&request](const std::string& name) { return request.getCookieValue(name); };
		}
	} // namespace

	std::string refused_cookie_note(const Wt::Http::Cookie& cookie)
	{
		constexpr std::size_t shown = 64;
		std::string           name;
		for(const char c: cookie.name().substr(0, shown))
		{
			const auto byte = static_cast<unsigned char>(c);
			name += byte <= 0x20 || byte == 0x7F ? '?' : c;
		}
		return "auth: refused to set the cookie named '" + name + "'";
	}

	google_http_answer google_callback_answer(const google_sign_in& google, const std::string* state,
	                                          const std::string* code, const std::string* error,
	                                          const cookie_lookup& cookie, bool secure, google_returns& returns)
	{
		if(state == nullptr)
		{
			return oauth_error();
		}
		auto onward = google.service().decodeState(*state);
		if(onward.empty())
		{
			return oauth_error();
		}

		// A press bound to the browser that loaded its page (Link, a claim's
		// Google) answers only that browser. Another one holding the nonce
		// came by a post forged into the pressing session from elsewhere
		// (login CSRF): sent to /members with a plain sentence, the press
		// forgotten so nothing is ever carried to it, nothing changed.
		const auto held_from = [&](const std::string& handle, const std::string* nonce) {
			return nonce == nullptr
			         ? google_returns::held_by::not_held
			         : returns.holds_from(handle, *nonce, cookie(std::string{browser_cookie_name_for(secure)}));
		};
		google_http_answer refused{302, std::string{paths::members_path}, {}, {}};
		const auto         refuse_other_browser = [&](const std::string& handle) {
      returns.forget(handle);
      add_cookie(refused, make_google_nonce_removal(handle, secure));
      add_cookie(refused, make_google_notice_cookie(returns.tell(google_returns::notice::other_browser), secure));
		};

		if(error != nullptr)
		{
			// Back to the page of the press this state names, and only for the
			// browser holding that press's nonce: anyone else goes to the
			// sign-in page, and no press is touched.
			const auto how =
			  *error == "access_denied" ? google_returns::outcome::cancelled : google_returns::outcome::failed;
			google_http_answer answer{302, std::string{paths::members_path}, {}, {}};
			if(const auto handle = returns.handle_for_state(onward))
			{
				const auto* const nonce = cookie(google_nonce_cookie_name(*handle, secure));
				if(held_from(*handle, nonce) == google_returns::held_by::other_browser)
				{
					refuse_other_browser(*handle);
					return refused;
				}
				if(nonce != nullptr)
				{
					if(auto back = returns.come_back(*handle, *nonce, how))
					{
						answer.location = std::move(*back);
						// The press is over: its nonce goes.
						add_cookie(answer, make_google_nonce_removal(*handle, secure));
					}
				}
			}
			return answer;
		}

		// A code goes on only from the browser that pressed: the request
		// must carry the nonce cookie of the press this state names. The
		// state alone is no proof, since it is in the authorize address the
		// presser can copy and send anyone: the session it names would then
		// exchange the code of whoever followed it, and sign that person's
		// account in for the presser (the final review's C1, for sign-in,
		// link and claim alike). Anyone else goes to the sign-in page, the
		// code dropped and no press touched.
		const auto handle = returns.handle_for_state(onward);
		if(!handle)
		{
			return {302, std::string{paths::members_path}, {}, {}};
		}
		const auto* const nonce = cookie(google_nonce_cookie_name(*handle, secure));
		switch(held_from(*handle, nonce))
		{
		case google_returns::held_by::not_held:
			return {302, std::string{paths::members_path}, {}, {}};
		case google_returns::held_by::other_browser:
			refuse_other_browser(*handle);
			return refused;
		case google_returns::held_by::ok:
			break;
		}

		// As Wt's own endpoint does: on to the pressing session's process,
		// which checks the state and exchanges the code.
		onward += onward.find('?') == std::string::npos ? '?' : '&';
		onward += "state=" + url_encode(*state);
		if(code != nullptr)
		{
			onward += "&code=" + url_encode(*code);
		}
		return {302, onward, {}, {}};
	}

	google_recheck recheck_google_sign_in(user_db& users, const google_returns::sign_in& waiting)
	{
		session_data who;
		if(!users.sign_in_google(waiting.identity, who))
		{
			return {std::nullopt, google_returns::notice::not_linked};
		}
		if(who.user_id != waiting.user_id)
		{
			return {std::nullopt, google_returns::notice::failed};
		}
		for(const auto& event: users.events_for(who.user_id))
		{
			if(event.id > waiting.event_baseline && ends_a_waiting_sign_in(event.event_type))
			{
				return {std::nullopt, google_returns::notice::failed};
			}
		}
		return {std::move(who), google_returns::notice::failed};
	}

	std::optional<std::string> google_off_warning(std::size_t google_only)
	{
		if(google_only == 0)
		{
			return std::nullopt;
		}
		return "Google sign-in is off, and " + std::to_string(google_only) +
		       (google_only == 1 ? " account signs in only with Google: it has"
		                         : " accounts sign in only with Google: they have") +
		       " no way in until Google is on again or a coach sends a claim link "
		       "(Manage in /admin/accounts shows \"Google (off)\").";
	}

	std::optional<google_candidate> google_candidate_for(user_db& users, const google_identity& identity)
	{
		// The baseline first: an event recorded while this answer is handled
		// is then above it, and the finish step refuses the sign-in.
		google_candidate candidate;
		candidate.event_baseline = users.latest_event_id();
		if(google_candidate_between_for_test)
		{
			google_candidate_between_for_test();
		}
		if(!users.sign_in_google(identity, candidate.who))
		{
			return std::nullopt;
		}
		return candidate;
	}

	google_http_answer google_finish_answer(user_db& users, const std::string* press, const cookie_lookup& cookie,
	                                        bool secure, google_returns& returns)
	{
		google_http_answer answer{302, std::string{paths::members_path}, {}, {}};
		// Before anything else, and nothing from it in a log: the handle comes
		// from the address, and it names a cookie.
		if(press == nullptr || !is_press_handle(*press))
		{
			return answer;
		}
		// The nonce is spent whatever happens next.
		add_cookie(answer, make_google_nonce_removal(*press, secure));
		const auto* const nonce = cookie(google_nonce_cookie_name(*press, secure));
		auto              taken = nonce == nullptr ? std::nullopt : returns.take(*press, *nonce);
		if(!taken)
		{
			return answer;
		}

		// A refusal hands the pressing tab's return page on with the notice,
		// so the landing page's next sign-in as the same account still
		// returns there; a success has already chosen its landing.
		const auto tell = [&](google_returns::notice what) {
			const bool refused = what != google_returns::notice::set_up;
			add_cookie(answer,
			           make_google_notice_cookie(returns.tell(what, refused ? taken->kept : tab_return{}), secure));
		};
		const auto     choice = browser_id_for(cookie(std::string{browser_cookie_name_for(secure)}));
		google_recheck again;
		std::string    raw;
		// The second look and the token it mints are one immediate write, so
		// no change to the account can land between them.
		bool minted = false;
		try
		{
			minted = users.in_one_write([&] {
				again = recheck_google_sign_in(users, *taken);
				if(google_finish_after_recheck_for_test)
				{
					google_finish_after_recheck_for_test();
				}
				if(!again.who)
				{
					return false;
				}
				again.who->browser_id = choice.id;
				raw                   = users.create_session_token(*again.who);
				return true;
			});
		}
		catch(const std::exception& e)
		{
			// SQLITE_BUSY at BEGIN IMMEDIATE, or any other failure of the
			// write: rolled back, no token. The press is spent, so the
			// landing page says it failed and the person presses again.
			std::cerr << "auth: a Google sign-in could not be finished: " << e.what() << '\n';
			tell(google_returns::notice::failed);
			return answer;
		}
		if(!minted)
		{
			// Refused by the second look, or (only with a transaction
			// already open, never on the finish's own user_db) not run.
			tell(again.who ? google_returns::notice::failed : again.refusal);
			return answer;
		}
		if(choice.minted)
		{
			add_cookie(answer, make_browser_cookie(choice.id, secure));
		}
		add_cookie(answer, make_session_cookie(raw, secure));
		if(taken->claimed)
		{
			tell(google_returns::notice::set_up);
		}
		answer.location = theme::safe_return(taken->landing);
		return answer;
	}

	google_callback_resource::google_callback_resource(const google_sign_in& google): m_google{google} {}

	google_callback_resource::~google_callback_resource()
	{
		beingDeleted();
	}

	google_http_answer google_callback_not_found()
	{
		return {404, {}, {}, "<html><body><h1>Not found</h1></body></html>"};
	}

	void google_callback_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
	{
		// This thread's database sessions, put back to rest after whatever
		// ran on it last (db/shared_connection.hpp).
		db::settle_this_thread();
		// Only the path itself: anything beneath it (Wt's moved /wt among
		// them, its own entry point removed) answers nothing usable.
		if(!request.pathInfo().empty())
		{
			write_answer(google_callback_not_found(), response);
			return;
		}
		write_answer(google_callback_answer(m_google, request.getParameter("state"), request.getParameter("code"),
		                                    request.getParameter("error"), cookies_of(request),
		                                    request.urlScheme() == "https"),
		             response);
	}

	google_finish_resource::google_finish_resource(std::string db_path): m_db_path{std::move(db_path)} {}

	google_finish_resource::~google_finish_resource()
	{
		beingDeleted();
	}

	void google_finish_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
	{
		// This thread's database sessions, put back to rest after whatever
		// ran on it last (db/shared_connection.hpp).
		db::settle_this_thread();
		const bool secure = request.urlScheme() == "https";
		try
		{
			user_db users{m_db_path};
			write_answer(google_finish_answer(users, request.getParameter("press"), cookies_of(request), secure),
			             response);
		}
		catch(const std::exception& e)
		{
			std::cerr << "auth: a Google sign-in could not be finished: " << e.what() << '\n';
			write_answer({302, std::string{paths::members_path}, {}, {}}, response);
		}
	}
} // namespace auth
