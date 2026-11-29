#pragma once

#include <string>
#include <utility>

#include "display/date_format.hpp"
#include "role.hpp"

namespace auth
{
	// The account's Dates and times setting (attendance display spec, "The
	// setting"). The defaults are what a signed-out visitor gets: the
	// browser's date order and the 12-hour clock.
	struct display_prefs
	{
		display::order_setting order{display::order_setting::browser};
		bool                   clock_24h{false};
	};

	// What one browser session knows about who is using it. Capabilities are
	// derived from the role at load time rather than stored, so a role change
	// cannot leave a stale capability set behind in the database.
	struct session_data
	{
		bool           logged_in{false};
		long long      user_id{0};
		std::string    username;
		std::string    display_name;
		role           user_role{role::student};
		capability_set capabilities{0};
		// Read from the account with the rest by fill_session_locked, and
		// updated in place by the /members save, so a change shows at once.
		display_prefs  prefs;
		// SHA-256 hex of this browser's raw sign-in token; empty when signed
		// out. It is what lets refresh_session tell a live sign-in from one
		// that has ended (password change, claim redeemed) while the tab stays open.
		std::string    token_hash;
		// This browser's id (change-password spec, addendum): the one this
		// Wt session's own initial request carried in its browser id cookie
		// (`__Host-northtown_browser` over HTTPS, `northtown_browser` over
		// HTTP), or the one it minted. Never a token row's. An explicit Sign
		// out replaces it with a new one. Unlike everything above it survives
		// a sign-out: clear_sign_in keeps it, so the next sign-in in this tab
		// is recorded against the same browser.
		std::string    browser_id;
	};

	// Signs `session` out and keeps its browser id. Every reset of a session
	// goes through this rather than `= session_data{}`, which would leave the
	// tab's next sign-in with no browser id: a row that a password change in
	// a sibling tab ends and a Sign out here leaves behind.
	inline void clear_sign_in(session_data& session)
	{
		auto browser_id    = std::move(session.browser_id);
		session            = session_data{};
		session.browser_id = std::move(browser_id);
	}
} // namespace auth
