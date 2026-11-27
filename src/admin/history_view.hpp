#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <string_view>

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

	// Why a revert refused.
	//
	// This exists because the screen has to SAY why. revert_to has five
	// distinct refusals and only one of them is "the snapshot is corrupt";
	// a single message covering all of them told a coach who hit the
	// slug conflict — the one reachable purely through ordinary use of the
	// CMS — two things that were both false, while the real reason went to
	// stderr where nobody would see it.
	enum class revert_error
	{
		none,
		// No revision with that id. Almost always a stale screen.
		unknown_revision,
		// The snapshot does not parse, or carries a different entity_kind
		// than the revision claims.
		unreadable_snapshot,
		// The entity was deleted AND its old id now belongs to something
		// else, so restoring it would overwrite a live row. Distinct from
		// slug_unusable: that one is about the name, this one about the row.
		// Not reachable through ordinary content creation — the content
		// tables AUTOINCREMENT and never reuse an id — but restore is the one
		// write whose id comes from a caller.
		id_taken,
		// Restoring the snapshot's slug would collide with content that has
		// since taken it, break the reserved-prefix rule, or restore a slug
		// no URL can carry.
		slug_unusable,
		// A backend or lock error. The revert rolled back.
		write_failed,
	};

	// The sentence to put in front of the person who pressed the button.
	//
	// Deliberately here rather than in the screen: the reasons are decided by
	// revert_to, and a caller that had to map them itself would be free to
	// map them wrongly — which is exactly the defect this replaces.
	std::string_view describe(revert_error reason);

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
	// `reason`, when given, is set on every path — revert_error::none on
	// success — so a caller can tell the person which of the five refusals
	// they hit. Optional so the database-level tests can ignore it.
	bool revert_to(long long   revision_id,
	               content_db&  content,
	               revision_db& revisions,
	               long long    actor_id,
	               revert_error* reason = nullptr);

	// A revision's entity as History and the Overview's Recent changes both
	// name it.
	struct entity_ref
	{
		std::string label;
		// False once the entity has been deleted. The row still renders —
		// history is append-only — and now so does its button: revert_to
		// restores a deleted entity rather than refusing it, so this flag
		// chooses the button's LABEL (Restore rather than Revert) instead
		// of suppressing it.
		bool        exists{false};
	};

	// What the entity is called now ("frc", "Tim", "Alpha Inc"), or
	// "#<id> (deleted)" with exists false. Defined in history_view.cpp.
	entity_ref entity_label(content_db& content, entity_kind kind, long long entity_id);
} // namespace admin
