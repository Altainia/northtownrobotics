#pragma once

#include <chrono>
#include <cstddef>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

#include "auth/tab_return.hpp"
#include "auth/user_db.hpp"

namespace auth
{
	// What became of one press of a Google button, shared between the Wt
	// session that pressed and the two static resources the browser comes back
	// through (google_callback_resource, google_finish_resource).
	//
	// A press has a public handle (in the finish step's address and in its
	// cookie's name) and a secret nonce (the cookie's value, HttpOnly, set in
	// the press's own response), so two tabs of one browser pressing at once
	// each keep their own. It also remembers the address the OAuth state names
	// (the pressing session's process), so a callback acts only on the press
	// its state belongs to, and only for the browser holding that press's
	// nonce.
	//
	// The Wt session that pressed is never signed in: a Google sign-in is
	// handed here as `ready`, and only a request carrying the press's nonce
	// can take it (google_finish_resource), which checks it again, sets the
	// sign-in cookie in its own response and sends the browser to a new Wt
	// session (spec 2026-12-08-google-sign-in, Task 3 fix rounds 1 and 2).
	class google_returns
	{
	public:
		using clock = std::chrono::steady_clock;

		// How long a press waits for the browser to come back, and how long
		// its nonce cookie lives: Wt keeps the session suspended for its
		// oauth2-redirect-timeout (600 s) at most, so a press abandoned with
		// Back leaves nothing behind for longer than that.
		static constexpr std::chrono::minutes lifetime{10};

		// What the callback learned when Google came back with an error.
		enum class outcome
		{
			waiting,
			cancelled,
			failed,
		};

		// A sign-in Google proved, waiting for the presser's browser. The
		// finish step signs in again with `identity` and refuses when the
		// account changed since (`event_baseline`).
		struct sign_in
		{
			google_identity identity;
			long long       user_id{0};
			// The newest auth_event row's id (any account's), read before
			// the answer's sign-in looked at the account: an event of the
			// account's above it refuses the finish.
			long long       event_baseline{0};
			// Where the browser lands, signed in: a path on this site.
			std::string     landing;
			// A claim set up with Google: the landing page says so.
			bool            claimed{false};
			// The pressing tab's return page, handed on to the landing page
			// when the finish refuses, so a sign-in after that still returns
			// there (a sign-in that succeeds has already chosen `landing`).
			tab_return      kept;
		};

		// What the page the finish step lands on says, once.
		enum class notice
		{
			set_up,
			not_linked,
			failed,
			// The browser came back from Google is not the one that loaded
			// the pressing page (a forged post into another browser's
			// session): refused at the callback, nothing changed.
			other_browser,
		};

		struct press
		{
			std::string handle; // 16 hex characters, public
			std::string nonce;  // 64 hex characters, the cookie's value
		};

		// The server's one registry.
		static google_returns& shared();

		// A press: its handle and nonce, remembering `return_url` (the page
		// that pressed, in its own Wt session) for a cancel to go back to, and
		// `state_url` (what the press's OAuth state decodes to). `browser`,
		// when not empty, binds the press to the browser id of the session
		// that pressed (session_data::browser_id): only a browser presenting
		// that id may come back through it (holds_from).
		press begin(std::string return_url, std::string state_url, std::string browser = {},
		            clock::time_point now = clock::now());

		// What holds_from found.
		enum class held_by
		{
			// Unknown or expired, or `nonce` is not the press's own.
			not_held,
			// The press's nonce, from a browser the press is not bound to.
			other_browser,
			ok,
		};

		// Whether the request presenting `nonce` and `browser` (its browser
		// id cookie, null when it sent none) may come back through the live
		// press `handle`, in one look under the lock, so a press expiring
		// between two questions is never answered "another browser": first
		// the nonce (holds), then the browser, any for an unbound press and
		// only its own for a bound one. The Wt event that pressed cannot see
		// the cookies its own request carried (Wt keeps the session's first
		// request's), so a forged post into the session from another browser
		// is found here, where that browser comes back from Google with its
		// own cookies.
		held_by holds_from(std::string_view handle, std::string_view nonce, const std::string* browser,
		                   clock::time_point now = clock::now()) const;

		// The handle of the live press whose state decodes to `state_url`.
		std::optional<std::string> handle_for_state(std::string_view state_url,
		                                            clock::time_point now = clock::now()) const;

		// Google answered the press `handle` with an error, for the browser
		// presenting `nonce`. Marks the press (`cancelled` for access_denied)
		// and answers its return address; nullopt, marking nothing, for an
		// unknown or expired handle or a nonce that is not the press's.
		std::optional<std::string> come_back(std::string_view handle, std::string_view nonce, outcome how,
		                                     clock::time_point now = clock::now());

		// Whether `nonce` is the live press `handle`'s own, spending nothing:
		// the callback asks it before it carries a code on to the press's
		// process, so only the browser that pressed delivers Google's answer
		// (the final review's C1).
		bool holds(std::string_view handle, std::string_view nonce, clock::time_point now = clock::now()) const;

		// The press's outcome, as the pressing session asks on its return.
		outcome outcome_of(std::string_view handle, clock::time_point now = clock::now()) const;

		// The pressing session hands its sign-in over; replaces any earlier.
		void ready(std::string_view handle, sign_in what, clock::time_point now = clock::now());

		// The finish step: the sign-in waiting for `handle`, taken once, and
		// only with the press's own nonce. Nullopt otherwise.
		std::optional<sign_in> take(std::string_view handle, std::string_view nonce,
		                            clock::time_point now = clock::now());

		// The sign-in waiting for `handle`, left in place: what a page
		// handed over, for tests and for nothing that signs anyone in.
		std::optional<sign_in> waiting_for(std::string_view handle, clock::time_point now = clock::now()) const;

		// Forgets a press (a new press from the same widget, or its end).
		void forget(std::string_view handle);

		// What the landing page hears: the notice, and the pressing tab's
		// return page (empty but for a refused sign-in's).
		struct heard
		{
			notice     what{notice::failed};
			tab_return back;
		};

		// A one-shot notice for the landing page's new Wt session: its token
		// (the value of a short-lived cookie the finish step sets), and the
		// notice with the return page it carries, taken once. Server-side
		// only: the path never travels in an address or a cookie.
		std::string          tell(notice what, tab_return back = {}, clock::time_point now = clock::now());
		std::optional<heard> told(std::string_view token, clock::time_point now = clock::now());

	private:
		struct entry
		{
			clock::time_point      started;
			std::string            nonce_hash;
			std::string            return_url;
			std::string            state_url;
			// Empty: unbound.
			std::string            browser;
			outcome                how{outcome::waiting};
			std::optional<sign_in> waiting_sign_in;
		};

		struct told_entry
		{
			clock::time_point started;
			heard             what;
		};

		// Drops entries past `lifetime`. Caller holds the lock.
		void         sweep_locked(clock::time_point now);
		entry*       find_locked(std::string_view handle, clock::time_point now);
		const entry* find_locked(std::string_view handle, clock::time_point now) const;

		mutable std::mutex                             m_mutex;
		std::map<std::string, entry, std::less<>>      m_entries;
		// Keyed by the token's SHA-256.
		std::map<std::string, told_entry, std::less<>> m_notices;
	};

	// Whether `handle` is one begin() could have made: exactly 16 lowercase
	// hex characters. A handle from outside (the finish step's ?press=) is
	// checked with this before it is used for anything, a cookie name above
	// all: Wt decodes %0D%0A into a real line break, and neither its cookies
	// nor its replies check for one.
	bool is_press_handle(std::string_view handle);

	// The press's nonce cookie, named after its handle:
	// northtown_google_<handle>, or __Host-northtown_google_<handle> over
	// HTTPS. HttpOnly, SameSite=Lax (it must come back with the top-level
	// navigation from Google), Path=/, google_returns::lifetime (10 minutes).
	std::string google_nonce_cookie_name(std::string_view handle, bool secure);

	// The landing page's one-shot notice cookie: northtown_google_said, or
	// __Host-northtown_google_said over HTTPS. HttpOnly, SameSite=Lax, Path=/,
	// one minute.
	inline constexpr std::string_view google_notice_cookie_name        = "northtown_google_said";
	inline constexpr std::string_view secure_google_notice_cookie_name = "__Host-northtown_google_said";

	constexpr std::string_view google_notice_cookie_name_for(bool secure)
	{
		return secure ? secure_google_notice_cookie_name : google_notice_cookie_name;
	}
} // namespace auth
