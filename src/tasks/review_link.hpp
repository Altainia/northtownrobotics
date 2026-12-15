#pragma once

#include <string>
#include <string_view>

namespace tasks
{
	// Which draft a review task reviews: the item's kind ("page", "robot",
	// "sponsor" or "event", admin::to_string(entity_kind)'s spelling) and its
	// id. Stored in the task_review table, one row per review task; a task
	// carrying one is locked to its draft (task_db::submit_review,
	// send_back_review and close_review are the only writes that change its
	// status, title, description, assignees or archive flag).
	//
	// The kind is text rather than admin::entity_kind so the tasks domain
	// depends on nothing in admin/.
	struct review_of
	{
		std::string kind;
		long long   entity_id{0};

		bool operator==(const review_of&) const = default;
	};

	// What every task screen says when a write is refused as
	// task_error::review_locked: a review task's status, title, description,
	// assignees and archiving change only through its draft.
	inline constexpr std::string_view review_locked_sentence = "This review moves with its draft.";

	// Under a review task's comment box: the board is team-wide, and a
	// review's comments quote a draft.
	inline constexpr std::string_view review_comment_note =
	  "The task board is seen by the whole team. Keep students' names and photo descriptions out of comments.";
} // namespace tasks
