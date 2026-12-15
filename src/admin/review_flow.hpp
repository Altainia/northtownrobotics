#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "admin/draft_db.hpp"
#include "admin/entity_snapshot.hpp"

struct render_context; // widgets/render_context.hpp

// The review workflow (docs/superpowers/specs/2026-12-14-draft-changes-review-
// design.md, "Review on the task board"): one review task per draft, made by
// the first Submit for review of someone without administer_site, moved by
// the draft (Submit → Review, Send back → In progress, assigned to the
// author), and archived by Publish, Discard draft or the item's delete. The
// task itself is task_db's (submit_review, send_back_review, close_review);
// these are the editors' half: the actor re-checked, the words, and every
// failure logged, never thrown.
namespace admin
{
	// The review task's description note, and the reasons it is archived with.
	inline constexpr std::string_view review_access_note = "Only coaches and site drafters can open the changes.";
	inline constexpr std::string_view review_reason_published = "Published";
	inline constexpr std::string_view review_reason_discarded = "Draft discarded";
	inline constexpr std::string_view review_reason_deleted   = "Deleted";

	// "Review: <subject_of's label>".
	std::string review_title(std::string_view label);
	// The description: a link to `changes_path` (the latest submission's
	// view, or the draft's), then review_access_note.
	std::string review_description(std::string_view changes_path);

	// What Submit for review hands draft_db::save beside the draft: the live
	// payload `payload` is compared with now (live_payload), and the signed-in
	// submitter. nullopt (logged) when live cannot be read: the draft is saved
	// without a submission rather than not at all.
	std::optional<submission_record> submission_for(const render_context& ctx, entity_kind kind, long long id,
	                                                const draft_payload& payload);

	// After a successful Submit for review (the submission itself was written
	// in draft_db::save's transaction, through its record argument): when the
	// submitter lacks administer_site, submit_review, its watchers the
	// submitter and every account holding administer_site and use_task_board;
	// a coach's Submit moves a review task already there back to Review and
	// makes none. Nothing for a signed-out session, a draft gone or an item
	// deleted. A review-task failure is logged and answered as the sentence for
	// the editor's note (nullopt: nothing to say); the submit stands.
	std::optional<std::string> after_submit(const render_context& ctx, entity_kind kind, long long id,
	                                        long long submitter);

	// Send back (coach only): the review task, made here for a draft
	// submitted before reviews existed, moved to In progress and assigned to
	// the author (the latest submission's submitter, else the draft's
	// saved_by), the draft marked sent back by the coach, and `note`, when not
	// blank, posted as the coach's comment. nullopt when it was sent back;
	// else the refusal's sentence ("There is no draft to send back.", …), or
	// an empty one when the sign-in has ended (the tab already retired:
	// return at once).
	std::optional<std::string> send_back(const render_context& ctx, entity_kind kind, long long id,
	                                     const std::string& note);

	// Publish, Discard draft and Delete call this after their own write
	// commits: the item's live review task, if any, Done and archived with
	// `reason`. A draft with no review task: nothing. Never throws.
	void close(const render_context& ctx, entity_kind kind, long long id, std::string_view reason);

	// What an editor's frame shows of the review, read now for its viewer.
	struct review_state
	{
		// Send back… is offered (to a holder of administer_site, while a
		// draft exists whose author is someone without it): the author's name.
		std::optional<std::string> send_back_to;
		// The draft is sent back: who sent it, and the review task to see.
		std::optional<std::string> sent_back_by;
		std::optional<long long>   task_id;
	};
	review_state review_state_of(const render_context& ctx, entity_kind kind, long long id, bool has_draft);
} // namespace admin
