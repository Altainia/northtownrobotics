#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /attendance/terminals (attendance spec §5): register a door terminal
	// (its key shown once), revoke one, see when each was last heard from,
	// and the entries the site refused, newest first.
	//
	// Admin-only by ROLE, not by a capability (spec §1): routing 404s anyone
	// else, and every press re-reads the actor and refuses again if the role
	// has changed since the screen was drawn. Reached from the admin
	// tab bar's Terminals tab, drawn inside the admin frame with that tab
	// current, and counted on the Overview ("Refused terminal entries" in
	// the last 7 days, attendance_db::refused_since).
	//
	// nullptr when the context carries no attendance store, which routing
	// turns into the site's 404.
	std::unique_ptr<Wt::WWidget> make_terminals_view(const render_context& ctx);
} // namespace admin
