#pragma once

#include <Wt/Auth/AuthService.h>
#include <Wt/Auth/GoogleService.h>
#include <Wt/Auth/Identity.h>
#include <Wt/Auth/OAuthService.h>

#include <functional>

#include <memory>
#include <optional>
#include <string>
#include <string_view>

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

		// A new process for the current WApplication, its scope the service's
		// authentication scope: Google's ordinary flow. The caller connects
		// authenticated() and starts it.
		std::unique_ptr<Wt::Auth::OAuthProcess> start() const;

	private:
		// Only from_config makes one: Wt's GoogleService reads its settings
		// unchecked, so the guard comes first.
		explicit google_sign_in(const std::optional<std::string>& e2e_base);

		Wt::Auth::AuthService                    m_auth;
		std::unique_ptr<Wt::Auth::GoogleService> m_service;
	};

	// One press of a Google button (Sign in with Google, or set up with
	// Google): starts Google's process for the current application and
	// answers once, with the Identity Google gave, in this Wt session. Held
	// by the widget that pressed, from the press until its next press or its
	// end; destroying it drops any answer still to come.
	class google_attempt
	{
	public:
		google_attempt(const google_sign_in& google, std::function<void(const Wt::Auth::Identity&)> answer);
		~google_attempt();
		google_attempt(const google_attempt&)            = delete;
		google_attempt& operator=(const google_attempt&) = delete;

		// True while an answer runs inside Wt's own redirect endpoint, which
		// is where Wt answers a session without JavaScript: that request's
		// response is only a refresh back to the page, already written with
		// the session's id before the answer runs. A sign-in there must not
		// renew the Wt session id (changeSessionId) in that request, or the
		// refresh names an id that no longer exists and lands in a new,
		// empty session; northtown_app renews it at the session's next event
		// instead (the refresh itself). With JavaScript Wt answers in the
		// page's own load event, and this is false.
		static bool answering_in_redirect();

	private:
		void returned(const Wt::Auth::Identity& identity);

		std::unique_ptr<Wt::Auth::OAuthProcess>          m_process;
		std::function<void(const Wt::Auth::Identity&)> m_answer;
	};
} // namespace auth
