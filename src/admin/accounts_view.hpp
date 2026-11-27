#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/accounts: every account, and Create account, for a holder of
	// manage_users. Today's user_admin_widget, moved here unchanged from
	// /members (which is now the member's own "My account") and drawn inside
	// the admin frame with Overview current, as /attendance/terminals is.
	//
	// Routing checks manage_users and 404s anyone else; user_db enforces
	// every rule again on each press regardless.
	std::unique_ptr<Wt::WWidget> make_accounts_view(const render_context& ctx);
} // namespace admin
