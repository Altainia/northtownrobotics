#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// What the account table shows: one role (or every role), and the
	// accounts whose display name or username contains `query`.
	struct account_filter
	{
		std::optional<auth::role> role;
		std::string               query;

		bool operator==(const account_filter&) const = default;
	};

	// The list's own address for a filter, in exactly one spelling:
	// /admin/accounts, /admin/accounts/role/student,
	// /admin/accounts/find/<query>, /admin/accounts/role/student/find/<query>.
	// Path segments rather than a query string, because Wt's internal paths
	// carry none; the query is the rest of the path, so a "/" in it survives.
	// A query is trimmed, and a '#' dropped from it (bookmarkUrl leaves '#'
	// unencoded, which would end the path there).
	std::string accounts_list_path(const account_filter& filter);

	// The inverse, for what follows /admin/accounts: "" is no filter;
	// anything that is not one of accounts_list_path's spellings is nullopt,
	// which routing turns into the site's 404.
	std::optional<account_filter> parse_account_filter(std::string_view rest);

	// Case-insensitive containment in the display name or the username, and
	// the role when one is chosen. A blank query matches everyone.
	bool account_matches(const auth::user_entry& user, const account_filter& filter);

	// "Students", "Coaches", … for a role chip.
	std::string role_plural(auth::role r);

	// Every /admin/accounts path to its screen: the table at
	// /admin/accounts and its filters, the create page at
	// /admin/accounts/new, an account's Manage page at /admin/accounts/<id>
	// and its pages asked in place: the delete confirmation at
	// /admin/accounts/<id>/delete, the new claim link's at /claim-link and
	// the display name's form at /name. nullptr
	// for anything else (the site's 404). Callers must already have checked
	// manage_users.
	std::unique_ptr<Wt::WWidget> make_accounts_screen(const std::string& path, const render_context& ctx);

	// Test seam: where the account list's last tick sent the focus ("" for
	// nowhere, or for any other screen).
	std::string accounts_live_focus_target(Wt::WWidget& screen);
} // namespace admin
