#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "admin/revision_db.hpp"
#include "content/content_db.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// How many rows the history screen shows. Every revision ever recorded is
	// retained — history is append-only — but a page that renders all of them
	// grows without bound, and the question a coach opens this screen with
	// ("what changed, and can I put it back") is always about the recent end.
	inline constexpr int history_row_limit = 100;

	// The /admin/history screen: recent revisions across every tier-1 entity,
	// newest first, each with a Revert button.
	std::unique_ptr<Wt::WWidget> make_history_view(const render_context& ctx);

	// Restore the content one revision holds, and record the state it replaced.
	//
	// A free function rather than a member of either store: it needs content_db
	// and revision_db both, and belongs to neither.
	//
	// Returns false and writes NOTHING when the revision is unknown, when its
	// snapshot does not parse, when its snapshot describes a different kind of
	// entity than the revision claims, or when the entity it names no longer
	// exists. Each of those refusals is load-bearing: a revert that "succeeded"
	// by restoring a default-constructed entity would blank live content AND
	// record the blanking as a successful revert, which is the one outcome
	// history exists to make impossible.
	//
	// On success it appends a revision holding the state it overwrote — never
	// deleting the one it restored — so the revert is itself revertible and
	// nothing can remove history through this path.
	bool revert_to(long long revision_id, content_db& content, revision_db& revisions, long long actor_id);
} // namespace admin
