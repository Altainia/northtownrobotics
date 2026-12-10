#pragma once

#include <Wt/Auth/AuthService.h>
#include <Wt/Auth/GoogleService.h>
#include <Wt/Auth/Identity.h>
#include <Wt/Auth/OAuthService.h>
#include <Wt/Signals/signals.hpp>
#include <Wt/Http/Cookie.h>
#include <Wt/WResource.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/google_returns.hpp"
#include "auth/session_data.hpp"
#include "auth/user_db.hpp"

namespace auth
{
	// The environment variable that points Google's three endpoints at the e2e
	// suite's fake Google (e2e/fake-google.ts). Test-only, like
	// NORTHTOWN_SIGNIN_MAX_PER_HOUR: never set in production, and the server
	// says so on stderr when it is.
	inline constexpr std::string_view google_e2e_base_variable = "NORTHTOWN_E2E_GOOGLE_BASE";

	// What the sign-in page says when Google answers with an account no
	// account here is linked to (spec 2026-12-08-google-sign-in, "Google never
	// creates an account"). It names no account, and says how to link one.
	inline constexpr std::string_view google_not_linked_sentence =
	  "That Google account isn't linked to an account here. Sign in with your password and link it in My "
	  "account, or ask a coach for a claim link.";

	// The claim page's order (spec 2026-12-08-google-sign-in, Goal 2): false
	// puts "Set up with a password" first and "or set up with Google" after
	// it; true swaps them, the words following. The partner put the password
	// first until the school's Google Workspace admin trusts the app; this is
	// the one place to change when that is done.
	inline constexpr bool claim_google_first = false;

	// What the sign-in and claim pages say when the person pressed Cancel at
	// Google (Google's access_denied).
	inline constexpr std::string_view google_cancelled_sentence =
	  "Google sign-in was cancelled. Nothing was changed.";

	// What /members says when a press bound to its browser came back from
	// Google in another browser (google_returns::notice::other_browser): a
	// post forged into the pressing session from elsewhere, or a browser id
	// changed since the page was opened. Nothing was changed.
	inline constexpr std::string_view google_other_browser_sentence =
	  "This page was opened in another browser, so nothing was changed. Open it again here to continue.";

	// What the sign-in and claim pages say when Google's answer could not be
	// read (Wt's process ended without an identity).
	inline constexpr std::string_view google_failed_sentence =
	  "Google did not confirm who you are, so nothing changed. Try again.";

	// Whether `base` may stand in for Google: http:// or https:// on exactly
	// localhost or 127.0.0.1, any port, any path. Anything else (another host,
	// a user-info part, a look-alike such as 127.0.0.1.example) is refused, so
	// a stray NORTHTOWN_E2E_GOOGLE_BASE in production cannot send the token
	// exchange, client secret and all, off this machine.
	bool is_local_test_base(std::string_view base);

	// The code to log for a Google exchange that failed, from the key of Wt's
	// OAuthProcess::error() ("Wt.Auth.OAuthService.invalid_client" is
	// "invalid_client"): Google's error code, or Wt's own ("badresponse"),
	// which say why a sign-in failed and name nobody. Anything but [a-z0-9_-],
	// or longer than 40, is "unknown", so a log line can carry nothing else.
	std::string google_error_code(std::string_view error_key);

	// Whether the running server's log leaves out Wt's Auth.OidcService, at
	// every level: it logs the userinfo body and unreadable ID tokens, which
	// hold the Google account id and email (never in a log: spec
	// 2026-12-08-google-sign-in, anti-goals). from_config leaves Google off
	// while it is false; wt_config.template.xml's log-config makes it true.
	bool google_logging_is_quiet();

	// Signing in with Google (spec 2026-12-08-google-sign-in), held for the
	// server's lifetime and shared by every session, as altinf holds its
	// GoogleService. Wt runs the exchange (Wt::Auth::GoogleService and its
	// OAuthProcess), checks Google's answer and hands back an Identity; this
	// class adds the startup guard and the test-only endpoints. Google is
	// never a proof of anything here: a change to how someone signs in is
	// proved by the current password (spec revised 2026-12-08), because
	// Google does not support re-authentication requests.
	//
	// The flow is always Wt's redirect, never its popup (Wt's default since
	// 4.8, and kept so on purpose): the popup's start is implementJavaScript,
	// which CLAUDE.md's JSlot hazard says does not survive a progressive page
	// load.
	class google_sign_in
	{
	public:
		// The service from wt_config.xml's google-oauth2-client-id,
		// -client-secret and -redirect-endpoint, or null when Google is off:
		// any of the three unset, a redirect endpoint whose path is empty or
		// "/" (Wt would deploy its callback over the application and every
		// Google sign-in would crash its session), or an `e2e_base` that is
		// not is_local_test_base. Says which once on stderr. `e2e_base`, when
		// given and local, points the auth, token and userinfo endpoints at
		// <base>/authorize, /token and /userinfo and says so on stderr. Needs
		// a WServer instance (it reads the configuration), and deploys Wt's
		// callback resource at once, so the redirect path answers from the
		// first request.
		static std::unique_ptr<google_sign_in> from_config(std::optional<std::string> e2e_base);

		// from_config(NORTHTOWN_E2E_GOOGLE_BASE when set and not blank).
		static std::unique_ptr<google_sign_in> from_config();

		~google_sign_in();
		google_sign_in(const google_sign_in&)            = delete;
		google_sign_in& operator=(const google_sign_in&) = delete;

		const Wt::Auth::OAuthService& service() const;

		// The path Google sends the browser back to (wt_config.xml's
		// google-oauth2-redirect-endpoint), where google_callback_resource is
		// mounted; Wt's own resource is moved beneath it and undeployed at once,
		// so that path is google_callback_resource's 404 (google_callback_not_found).
		std::string callback_path() const;
		// Where google_finish_resource is mounted: callback_path() + "/finish".
		std::string finish_path() const;

		// A new process for the current WApplication, its scope the service's
		// authentication scope: Google's ordinary flow. The caller connects
		// authenticated() and starts it.
		std::unique_ptr<Wt::Auth::OAuthProcess> start() const;

	private:
		class service_type;

		// Only from_config makes one: Wt's GoogleService reads its settings
		// unchecked, so the guard comes first.
		explicit google_sign_in(const std::optional<std::string>& e2e_base);

		Wt::Auth::AuthService         m_auth;
		std::unique_ptr<service_type> m_service;
	};

	// What one press of a Google button came to.
	struct google_answer
	{
		enum class kind
		{
			// Google named an account: `identity`.
			identity,
			// The person pressed Cancel at Google.
			cancelled,
			// Anything else: the exchange failed, or Google's answer named no
			// account.
			failed,
		};
		kind            what{kind::failed};
		google_identity identity{};
	};

	// One press of a Google button (Sign in with Google, or set up with
	// Google), held by the widget that pressed from the press until its next
	// press or its end.
	//
	// The press registers itself (google_returns: a public handle, a secret
	// nonce, and the address its OAuth state decodes to), sets the nonce in a
	// cookie named after the handle in its own response, and leaves for
	// Google (a full-page redirect). Whatever Google answers, `answer` is
	// called once, in this Wt session, with what the page should say: an
	// identity, a cancel or a failure. A cancel comes back through
	// google_callback_resource to the pressing page, and is answered when the
	// session resumes.
	//
	// The session is never signed in here: a sign-in Google proved goes to
	// finish(), which hands it to the finish step that only the presser's
	// browser (its nonce cookie) can take.
	class google_attempt
	{
	public:
		// `browser`, when not empty, binds the press to that browser id
		// (google_returns::begin): Link and a claim's Google pass the session's
		// own (session_data::browser_id), so a press posted into the session
		// from another browser is refused when that browser comes back.
		google_attempt(const google_sign_in& google, std::function<void(const google_answer&)> answer,
		               std::string browser = {});
		~google_attempt();
		google_attempt(const google_attempt&)            = delete;
		google_attempt& operator=(const google_attempt&) = delete;

		// Hands a sign-in to the finish step and sends the browser there: at
		// once with JavaScript; without it, when the browser comes back to
		// this session (Wt answers inside its own redirect endpoint, whose
		// response is already a refresh back to the page). `claimed` makes the
		// landing page say the account was set up with Google. `kept` is the
		// pressing tab's return page, which a refused finish hands on to the
		// landing page (google_returns::sign_in::kept).
		void finish(const session_data& who, const google_identity& identity, long long event_baseline,
		            std::string landing, bool claimed, tab_return kept = {});

		// The finish step's address for this press, for a page's "Continue".
		const std::string& finish_url() const { return m_finish_url; }

	private:
		void answer_once(const google_answer& what);
		void resumed();

		std::unique_ptr<Wt::Auth::OAuthProcess>   m_process;
		std::function<void(const google_answer&)> m_answer;
		std::string                               m_handle;
		std::string                               m_finish_url;
		bool                                      m_answered{false};
		bool                                      m_finished{false};
		bool                                      m_finish_on_return{false};
		Wt::Signals::connection                   m_resumed;
	};

	// What one of the Google resources answers, built without Wt's request
	// and response types so it can be tested: a status, a Location, the
	// Set-Cookie values and a body.
	struct google_http_answer
	{
		int                      status{302};
		std::string              location;
		std::vector<std::string> set_cookies;
		std::string              body;
	};

	// The log line for a cookie this site built and set_cookie_header
	// refused: its name (control bytes and spaces shown as '?', cut to 64
	// bytes), never its value, which is a secret nonce or a sign-in token.
	std::string refused_cookie_note(const Wt::Http::Cookie& cookie);

	// The browser's cookie of that name, or null.
	using cookie_lookup = std::function<const std::string*(const std::string& name)>;

	// Google's redirect endpoint (callback_path(), google_callback_resource),
	// in place of Wt's own:
	// - a code goes on to the pressing session's process, as Wt's endpoint
	//   would (its state, HMAC-signed by Wt, names the process), but only
	//   for the browser holding the nonce of the press that state names:
	//   the state is in the authorize address anyone can be sent, and the
	//   process's ?wtd= address lets any browser into that session, so any
	//   other request goes to /members, the code dropped and no press
	//   touched (the final review's C1);
	// - an error goes back to the page of the press the state names, and only
	//   for the browser holding that press's nonce, which then says what
	//   happened; any other error goes to /members, touching no press (a
	//   cross-site link carrying someone else's state cancels nothing, and
	//   never sends a browser into another session);
	// - no state, or one that does not decode, is Wt's 400 "OAuth
	//   Authentication error".
	google_http_answer google_callback_answer(const google_sign_in& google, const std::string* state,
	                                          const std::string* code, const std::string* error,
	                                          const cookie_lookup& cookie, bool secure,
	                                          google_returns& returns = google_returns::shared());

	// What the finish step finds when it looks again at a waiting sign-in:
	// the account's session when Google still signs it in and nothing about
	// the account changed since Google answered (no new auth_event of a kind
	// that ends or narrows a sign-in: a role, password, Google link or claim
	// change, or the account removed); otherwise why not.
	struct google_recheck
	{
		std::optional<session_data> who;
		google_returns::notice      refusal{google_returns::notice::failed};
	};
	google_recheck recheck_google_sign_in(user_db& users, const google_returns::sign_in& waiting);

	// The one startup line while Google is off and some accounts sign in
	// only with Google (user_db::google_only_count): how many, never who,
	// and the remedy. None for zero.
	std::optional<std::string> google_off_warning(std::size_t google_only);

	// Google's answer for a sign-in, made ready for the finish step: the
	// event baseline read first, then the account Google signs in. Null for
	// a Google account linked to no account (sign_in_google's refusal). So
	// a change recorded while the answer is handled is above the baseline,
	// and the finish refuses it.
	struct google_candidate
	{
		session_data who;
		long long    event_baseline{0};
	};
	std::optional<google_candidate> google_candidate_for(user_db& users, const google_identity& identity);

	// Test seams: run between google_candidate_for's baseline and its
	// sign-in, and inside the finish step's write between the re-check and
	// the mint. Unset outside tests.
	inline std::function<void()> google_candidate_between_for_test;
	inline std::function<void()> google_finish_after_recheck_for_test;

	// The finish step (finish_path()?press=<handle>, google_finish_resource):
	// only a request carrying the press's nonce cookie takes the waiting
	// sign-in, which is checked again (recheck_google_sign_in). Then it mints
	// the sign-in token, sets the session cookie, clears the nonce, leaves a
	// one-shot notice for a claim, and sends the browser to the landing page
	// (its segments percent-encoded) in a new Wt session. Anything else
	// clears the nonce and goes to /members signed out, with a notice saying
	// why when the press was found.
	google_http_answer google_finish_answer(user_db& users, const std::string* press, const cookie_lookup& cookie,
	                                        bool secure, google_returns& returns = google_returns::shared());

	// What google_callback_resource answers for any path beneath its own
	// (a request with extra path info, Wt's moved /oauth2callback/wt among
	// them): a 404, forwarding nothing.
	google_http_answer google_callback_not_found();

	class google_callback_resource final: public Wt::WResource
	{
	public:
		explicit google_callback_resource(const google_sign_in& google);
		~google_callback_resource() override;
		void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

	private:
		const google_sign_in& m_google;
	};

	class google_finish_resource final: public Wt::WResource
	{
	public:
		explicit google_finish_resource(std::string db_path);
		~google_finish_resource() override;
		void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

	private:
		std::string m_db_path;
	};
} // namespace auth
