#pragma once

#include <exception>
#include <functional>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "content/content_db.hpp"

// The one write of a move on a list whose order is live and outside drafts
// (list_order.hpp): the Pages list's menu order and the Sponsors list's order
// within a tier. The screen supplies what is its own (where the item lands,
// its History snapshot, the order's write); the sequence, and so every rule
// about History, is here once.
namespace admin
{
	enum class list_move_outcome
	{
		moved,
		// The place drawn is gone (list_order.hpp's place_in_list), or the
		// order could not be written for the same reason.
		stale,
		// The reader may not move this item (a drafter's live one).
		live,
		// Dropped back where it was: nothing written, nothing said.
		unchanged,
		// History or the order could not be written.
		failed
	};

	struct list_move_plan
	{
		list_move_outcome outcome{list_move_outcome::failed};
		// The whole list's new order, when outcome is moved.
		std::vector<long long> order;
	};

	struct list_move_steps
	{
		entity_kind      kind{entity_kind::page};
		long long        id{0};
		long long        actor{0};
		std::string_view summary;
		// For the log line: "the pages", "the sponsors".
		std::string_view what;
		// What the move does to the order as stored now. Called under the
		// content write lock (a transaction_scope), twice for a move: before
		// History is recorded, and again with the write.
		std::function<list_move_plan()> plan;
		// The item as it stands now, in History's form; nullopt when it is
		// gone.
		std::function<std::optional<std::string>()> snapshot;
		// Writes `order` inside that scope: false, nothing written.
		std::function<bool(const std::vector<long long>&)> write;
	};

	// History is another connection to the file (revision_db), so it cannot
	// share the order's transaction, and recording it from inside the content
	// scope would wait on the lock this thread holds. So, as a revert does:
	// the move is planned, History is recorded, then the order is planned
	// again and written under one lock. History that cannot be written moves
	// nothing; an order that is then not written (it failed, or the list
	// changed in between) has its reorder row withdrawn, so History never
	// shows a reorder that did not happen. Never throws.
	inline list_move_outcome run_list_move(content_db& content, revision_db& revisions, const list_move_steps& steps)
	{
		auto                     result = list_move_outcome::failed;
		std::optional<long long> recorded;
		try
		{
			{
				content_db::transaction_scope scope{content};
				result = steps.plan().outcome;
			}
			if(result == list_move_outcome::moved)
			{
				result = list_move_outcome::failed;
				if(const auto now = steps.snapshot(); now.has_value())
				{
					recorded = revisions.record(steps.kind, steps.id, *now, steps.actor, std::string{steps.summary});
					content_db::transaction_scope scope{content};
					const auto                    again = steps.plan();
					result                              = again.outcome;
					if(again.outcome == list_move_outcome::moved)
					{
						result = steps.write(again.order) ? list_move_outcome::moved : list_move_outcome::stale;
						if(result == list_move_outcome::moved)
						{
							scope.commit();
						}
					}
				}
			}
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: the new order of " << steps.what << " was not saved: " << e.what() << "\n";
			result = list_move_outcome::failed;
		}
		if(recorded.has_value() && result != list_move_outcome::moved)
		{
			// Logged by withdraw_reorder when it cannot; the row then holds
			// the item as it still is, with no Revert (history_view.cpp).
			revisions.withdraw_reorder(*recorded);
		}
		return result;
	}
} // namespace admin
