#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "widgets/render_context.hpp"

namespace admin
{
	// How many recent revisions the overview shows.
	//
	// Small on purpose. The overview answers "is anything wrong right now";
	// "what changed, and can I put it back" is the history screen's question,
	// and it shows history_row_limit rows for it.
	inline constexpr int dashboard_revision_limit = 5;

	// The /admin overview (layout overhaul spec §7): a tile for each list
	// with work in it, the five most recent changes, and the button that
	// writes the database back out to content fixtures. Each tile links to
	// its worklist's own page (admin/worklist_pages.hpp).
	std::unique_ptr<Wt::WWidget> make_dashboard(const render_context& ctx);
} // namespace admin
