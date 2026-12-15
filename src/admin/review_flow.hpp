#pragma once

#include <functional>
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
	// view, or the draft's), absolute on `site_url` (site_link: it is read on
	// the task page and in mail), then review_access_note.
	std::string review_description(std::string_view site_url, std::string_view changes_path);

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
	// makes none. Nothing for a draft gone or an item deleted. The sign-in is
	// not re-checked: the caller's Submit just did, and the task follows the
	// write it made. A draft gone by the time the task is written (a Publish
	// or Discard draft elsewhere) archives the task at once, so no live review
	// outlives its draft. A review-task failure is logged and answered as the
	// sentence for the editor's note (nullopt: nothing to say); the submit
	// stands.
	std::optional<std::string> after_submit(const render_context& ctx, entity_kind kind, long long id,
	                                        long long submitter);

	// Send back (coach only): the review task, made here for a draft
	// submitted before reviews existed, moved to In progress and assigned to
	// the author (the latest submission's submitter, else the draft's
	// saved_by), the draft marked sent back by the coach (first: a task step
	// that fails puts the mark back as it was; a draft gone once the task has
	// moved archives it and is refused as no draft; a prior mark is put back
	// with its own sender and time), and `note`, when not blank, posted as
	// the coach's comment. `draft_version` is the draft the coach's editor
	// showed: a draft at any other version (submitted again since) is
	// refused, checked again under the mark's write lock. nullopt when it was
	// sent back; else the refusal's sentence ("There is no draft to send
	// back.", "The draft changed since you opened it. Nothing was sent
	// back.", "The person who submitted this draft can no longer draft." for
	// an author without use_task_board or draft_content now, or with
	// administer_site), or an empty one when the sign-in has ended (the tab
	// already retired: return at once).
	std::optional<std::string> send_back(const render_context& ctx, entity_kind kind, long long id,
	                                     const std::string& note, int draft_version);

	// Publish, Discard draft and Delete call this after their own write
	// commits: the item's live review task, if any, Done and archived with
	// `reason` by `actor`. A draft with no review task: nothing. The sign-in
	// is not re-checked (the write it follows has committed). Never throws.
	void close(const render_context& ctx, entity_kind kind, long long id, std::string_view reason, long long actor);

	// What an editor's frame shows of the review, read now for its viewer.
	struct review_state
	{
		// Send back… is offered (to a holder of administer_site, while a
		// draft exists whose author may still take it up: use_task_board and
		// draft_content held now, administer_site not): the author's name.
		std::optional<std::string> send_back_to;
		// Send back… is not offered to a holder of administer_site because the
		// draft's author, an account still there and not a coach, can no
		// longer take it up: the author's name, for the note that says so.
		std::optional<std::string> cannot_send_back_to;
		// The draft is sent back: who sent it, and the review task to see.
		std::optional<std::string> sent_back_by;
		std::optional<long long>   task_id;
	};
	review_state review_state_of(const render_context& ctx, entity_kind kind, long long id, bool has_draft);
} // namespace admin

namespace admin::testing
{
	// A test seam: called, when set, by after_submit and send_back between
	// their draft checks and the review task's first write, so a test can
	// remove the draft in that window (a Publish or Discard draft in another
	// session). Never set outside tests.
	inline std::function<void()> review_before_task_write;
} // namespace admin::testing
