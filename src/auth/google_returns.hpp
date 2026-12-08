#pragma once

#include <chrono>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "auth/session_data.hpp"

namespace auth
{
	// What became of one press of a Google button, shared between the Wt
	// session that pressed and the two static resources the browser comes back
	// through (google_callback_resource, google_finish_resource). Keyed by the
	// press's nonce, which only the presser's browser holds (an HttpOnly
	// cookie set in the press's own response), never by anything in a URL.
	//
	// The Wt session that pressed is never signed in: a Google sign-in is
	// handed here as `ready`, and only a request carrying the nonce cookie can
	// take it (google_finish_resource), which sets the sign-in cookie in its
	// own response and sends the browser to a new Wt session. So no request
	// that lacks the nonce, whoever sends it with whatever session id, can
	// come away signed in (spec 2026-12-08-google-sign-in, Task 3 fix round 1).
	class google_returns
	{
	public:
		using clock = std::chrono::steady_clock;

		// How long a press waits for the browser to come back: Wt keeps the
		// session suspended for its oauth2-redirect-timeout (600 s) at most.
		static constexpr std::chrono::minutes lifetime{15};

		// What the callback learned when Google came back with an error.
		enum class outcome
		{
			waiting,
			cancelled,
			failed,
		};

		// A sign-in waiting for the presser's browser.
		struct sign_in
		{
			session_data who;
			// Where the browser lands, signed in: a path on this site.
			std::string landing;
		};

		// The server's one registry.
		static google_returns& shared();

		// A press: a fresh nonce (64 hex characters) for the presser's cookie,
		// remembering `return_url`, the address of the page that pressed (its
		// own Wt session), for a cancel to go back to.
		std::string begin(std::string return_url, clock::time_point now = clock::now());

		// Google answered with an error for the browser holding `nonce`
		// (`cancelled` for access_denied, the person's own Cancel). Marks the
		// press and answers its return address; nullopt for an unknown or
		// expired nonce.
		std::optional<std::string> come_back(std::string_view nonce, outcome how,
		                                     clock::time_point now = clock::now());

		// The press's outcome, as the pressing session asks on its return.
		outcome outcome_of(std::string_view nonce, clock::time_point now = clock::now()) const;

		// The pressing session hands its sign-in over; replaces any earlier.
		void ready(std::string_view nonce, sign_in what, clock::time_point now = clock::now());

		// Whether a sign-in is waiting for this nonce.
		bool is_ready(std::string_view nonce, clock::time_point now = clock::now()) const;

		// The finish step: the sign-in waiting for this nonce, taken once.
		// Nullopt for an unknown, expired or not-yet-ready nonce.
		std::optional<sign_in> take(std::string_view nonce, clock::time_point now = clock::now());

		// Forgets a press (a new press from the same widget, or its end).
		void forget(std::string_view nonce);

	private:
		struct entry
		{
			clock::time_point      started;
			std::string            return_url;
			outcome                how{outcome::waiting};
			std::optional<sign_in> waiting_sign_in;
		};

		// Drops entries past `lifetime`. Caller holds the lock.
		void sweep_locked(clock::time_point now);
		const entry* find_locked(std::string_view nonce, clock::time_point now) const;
		entry*       find_locked(std::string_view nonce, clock::time_point now);

		mutable std::mutex                       m_mutex;
		// Keyed by the nonce's SHA-256, so the map never holds what the cookie
		// holds.
		std::map<std::string, entry, std::less<>> m_entries;
	};

	// The nonce cookie: HttpOnly, SameSite=Lax (it must come back with the
	// top-level navigation from Google), Path=/, 15 minutes, Secure and
	// __Host- on HTTPS.
	inline constexpr std::string_view google_nonce_cookie_name        = "northtown_google";
	inline constexpr std::string_view secure_google_nonce_cookie_name = "__Host-northtown_google";

	constexpr std::string_view google_nonce_cookie_name_for(bool secure)
	{
		return secure ? secure_google_nonce_cookie_name : google_nonce_cookie_name;
	}
} // namespace auth
