#pragma once

#include <Wt/Auth/AuthService.h>
#include <Wt/Auth/GoogleService.h>
#include <Wt/Auth/OAuthService.h>

#include <chrono>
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

	// Signing in with Google (spec 2026-12-08-google-sign-in), held for the
	// server's lifetime and shared by every session, as altinf holds its
	// GoogleService. Wt runs the exchange (Wt::Auth::GoogleService and its
	// OAuthProcess), checks Google's answer and hands back an Identity; this
	// class adds only what the site needs on top: the startup guard, the
	// fresh-sign-in proof and reading the proof's sign-in time.
	//
	// The flow is always Wt's redirect, never its popup (Wt's default since
	// 4.8, and kept so on purpose): with a popup, OAuthProcess's constructor
	// bakes the authorization URL into script before a subclass's override
	// of authorizationEndpoint() exists, so a proof's prompt=login would never
	// reach Google. The popup's script is also a JSlot-like implementJavaScript,
	// which CLAUDE.md's hazard says does not survive a progressive page load.
	class google_sign_in
	{
	public:
		// The service from wt_config.xml's google-oauth2-client-id,
		// -client-secret and -redirect-endpoint, or null when Google is off:
		// any of the three unset, or a redirect endpoint whose path is empty
		// or "/" (Wt would deploy its callback over the application and every
		// Google sign-in would crash its session). Says which once on stderr.
		// `e2e_base`, when given, points the auth, token and userinfo
		// endpoints at <base>/authorize, /token and /userinfo and says so on
		// stderr. Needs a WServer instance (it reads the configuration), and
		// deploys Wt's callback resource at once, so the redirect path answers
		// from the first request.
		static std::unique_ptr<google_sign_in> from_config(std::optional<std::string> e2e_base);

		// from_config(NORTHTOWN_E2E_GOOGLE_BASE when set and not blank).
		static std::unique_ptr<google_sign_in> from_config();

		~google_sign_in();
		google_sign_in(const google_sign_in&)            = delete;
		google_sign_in& operator=(const google_sign_in&) = delete;

		const Wt::Auth::OAuthService& service() const;

		// A new process for the current WApplication, its scope the service's
		// authentication scope. `fresh` asks Google for a fresh sign-in
		// (prompt=login&max_age=0 on the authorization request), never its
		// one-click account chooser: a proof ("Google again") must not pass on
		// a lab computer still signed in to Google. Signing in uses fresh =
		// false, Google's ordinary flow. The caller connects authenticated()
		// (or authorized(), for the token and its auth_time) and starts it.
		std::unique_ptr<Wt::Auth::OAuthProcess> start(bool fresh) const;

		// The authorization endpoint, with its fresh-sign-in parameters, that
		// a process made by start() sends the browser to (before Wt adds the
		// client id, redirect, scope, response type and state). For tests,
		// which cannot read Wt's redirect.
		static std::string authorization_request(const Wt::Auth::OAuthProcess& process);

		// When Google says the person signed in: the ID token's auth_time
		// claim, decoded but not re-verified (the token came straight from
		// Google's token endpoint over TLS, in Wt's exchange). nullopt for a
		// missing or malformed token or claim.
		static std::optional<std::chrono::sys_seconds> auth_time_of(const Wt::Auth::OAuthAccessToken& token);

	private:
		// Only from_config makes one: Wt's GoogleService reads its settings
		// unchecked, so the guard comes first.
		explicit google_sign_in(const std::optional<std::string>& e2e_base);

		Wt::Auth::AuthService                    m_auth;
		std::unique_ptr<Wt::Auth::GoogleService> m_service;
	};
} // namespace auth
