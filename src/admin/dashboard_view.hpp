#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "widgets/render_context.hpp"

namespace admin
{
	// How many recent revisions the dashboard shows.
	//
	// Small on purpose. The dashboard answers "is anything wrong right now";
	// "what changed, and can I put it back" is the history screen's question,
	// and it shows history_row_limit rows for it.
	inline constexpr int dashboard_revision_limit = 5;

	// The marker the recreation uses for something the live site does not
	// publish. Spelled once, here, because README.md and docs/known-issues.md
	// both carry a `grep -rn` count of it and the dashboard's number has to be
	// the same number.
	inline constexpr const char* needs_input_marker = "NEEDS-INPUT";

	// The /admin overview: what the site currently holds, what it is still
	// missing, what changed recently, and the button that writes the database
	// back out to content fixtures.
	std::unique_ptr<Wt::WWidget> make_dashboard(const render_context& ctx);
} // namespace admin
