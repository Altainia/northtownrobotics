#include "tasks/digest_source.hpp"

#include <exception>
#include <iostream>
#include <string>
#include <utility>

#include "auth/capability.hpp"
#include "auth/role.hpp"

namespace tasks
{
	// English for a raw task_event/notification kind, shaped to fit
	// STRAIGHT into compose_task_digest's own template
	// (actor + " " + phrase + " on \"" + title + "\""), never a bare
	// token — the digest is mail, not a debug log, and "blocker_added"
	// or "blocked" printed verbatim reads as neither English nor true
	// (the actor did not literally block the NAMED task; a linked task
	// of theirs did, which is the whole point of the fan-out this
	// feature exists for).
	//
	// A second function rather than a reuse of notifications_view.cpp's
	// own verb_phrase (notifications_view.hpp): that one is written for a
	// screen that never repeats the title ("blocked this task."), so
	// splicing its text straight into a template that appends its own
	// " on \"title\"" produces "blocked this task on \"Wire the
	// intake\"" — exactly the redundant, still-misleading sentence this
	// fix exists to avoid. What keeps the two in step is the root word
	// chosen for each kind (both say "blocker", both say "restored",
	// …): change one's vocabulary for a kind and change the other's the
	// same way, so a member reads one voice across screen and mail even
	// though neither function calls the other.
	std::string digest_verb(const std::string& kind)
	{
		if(kind == "created")
			return "created";
		if(kind == "edited")
			return "edited";
		if(kind == "moved")
			return "moved";
		if(kind == "archived")
			return "archived";
		if(kind == "unarchived")
			return "restored";
		if(kind == "commented")
			return "commented";
		if(kind == "mentioned")
			return "mentioned you";
		// The template appends " on \"title\"": "edited your comment on ...".
		if(kind == "comment_edited")
			return "edited your comment";
		if(kind == "comment_deleted")
			return "deleted your comment";
		if(kind == "assignee_purged")
			return "removed a departed assignee";
		if(kind == "attachment_removed")
			return "removed an attachment";
		// Not the screen's "assigned you to" / "removed you from": the
		// template appends " on \"title\"", and "assigned you to on
		// \"Chassis mount\"" is not English. Same root words as the
		// screen's (assign, remove) all the same.
		if(kind == "assigned")
			return "assigned you";
		if(kind == "unassigned")
			return "removed you as an assignee";
		// Not "blocked" / "unblocked" bare -- "Ada blocked on \"Title\""
		// reads as Ada herself being stuck, the opposite of what
		// happened. "put a block" / "lifted the block" keep the same
		// noun notifications_view's sentence uses ("block") without
		// claiming a direct action on the named task.
		if(kind == "blocked")
			return "put a block";
		if(kind == "unblocked")
			return "lifted the block";
		if(kind == "blocker_added")
			return "added a blocker";
		if(kind == "blocker_removed")
			return "removed a blocker";
		// The template appends " on \"title\"", and a review task's title
		// already says what is reviewed: "submitted changes for review on
		// \"Review: Draft of the FRC page\"".
		if(kind == "review_submitted")
			return "submitted changes for review";
		// Unreachable through the fixed set task_db writes today, but a
		// raw token is still nothing to hand someone's inbox if that
		// set ever grows a kind this chain has not caught up with --
		// tasks::verb_phrase keeps the identical fallback
		// for the identical reason.
		return "updated";
	}

	std::vector<mail::task_digest_recipient> digest_recipients(task_db& tasks_store, auth::user_db& users,
	                                                           const mail::digest_due_predicate& is_due)
	{
		std::vector<mail::task_digest_recipient> out;

		for(const auto& candidate: tasks_store.digest_candidates())
		{
			// Each candidate in its own try, for the same reason
			// mail_service.cpp wraps each recipient in one: one bad address,
			// or one corrupt row, must not stop everyone after them in the
			// list from being mailed.
			//
			// It has to be HERE and not only there. The try in mail_service
			// wraps the watermark read, the compose and the enqueue — all of
			// which operate on an already-built list. Every fallible
			// per-member call is in this loop instead: find_user_by_id,
			// verified_email and the due check each open a lookup that
			// resolves through resultValue(), and unread_for() reads the
			// member's notification rows. Without this, one throwing row for
			// one member abandons the whole list, and NOBODY is mailed — that
			// tick and every tick after it.
			try
			{
				const auto member = users.find_user_by_id(candidate.user_id);

				// The same capability gate every other way off this board applies
				// — the /tasks route, the notification badge, the members panel,
				// and attachment_resource::authorized. A digest is an egress path
				// like any of those, and it is the one that keeps sending after
				// the member has stopped visiting.
				//
				// It matters because change_role purges neither the digest
				// preference nor the watches, and role::parent holds no
				// capabilities at all: without this, a student moved to parent
				// keeps receiving a daily mail of task titles, actor names and
				// event kinds for a board that now 404s them.
				if(!member.has_value() ||
				   !auth::can(auth::capabilities_for(member->user_role), auth::capability::use_task_board))
				{
					continue;
				}

				const auto address = users.verified_email(candidate.user_id);
				if(!address.has_value())
				{
					// No address, or an unverified one — the two are deliberately
					// indistinguishable here, as everywhere.
					continue;
				}

				// The due check, HERE rather than applied to the finished list
				// by mail_service afterwards. Everything below this line is the
				// expensive half — unread_for() and an actor lookup per row —
				// and on every tick before this member's chosen time, and on
				// every tick after a digest has actually gone out to them, the
				// answer is that they are not owed anything, so none of it
				// should run.
				//
				// What it does NOT skip: a member who is due and has nothing
				// unread. mail_service deliberately does not stamp their
				// watermark for an empty digest (so activity arriving later the
				// same day is not treated as covered), which means this stays
				// true and they are rescanned on every tick from their chosen
				// time until midnight. On a quiet board that is the common
				// steady state, and it is a DECISION rather than a residual:
				// measured at ~10ms per tick for 25 members watching 10 tasks
				// each — about a second of CPU a day, on the sending thread —
				// against fixes that cost either a lost digest or a `tasks`
				// migration. docs/known-issues.md has the numbers, the three
				// candidate fixes, and what would reopen it.
				//
				// It sits after the capability gate and after the address
				// lookup because the predicate is keyed on a real VERIFIED
				// address: mail's watermark rows are keyed by address, and
				// there is nothing to look one up under until here.
				//
				// Deliberately INSIDE this candidate's try, not above the loop.
				// Answering it reads mail's watermark row through resultValue(),
				// which throws on a duplicate — so a corrupt watermark row now
				// costs exactly the one member their digest instead of aborting the list and
				// mailing nobody.
				if(!is_due(*address, candidate.digest_at_minutes))
				{
					continue;
				}

				mail::task_digest_recipient r;
				r.address           = *address;
				r.digest_at_minutes = candidate.digest_at_minutes;
				// The member's own Dates and times. No Accept-Language reaches
				// a mail, so "the browser's" resolves to the site default.
				const auto prefs = users.display_prefs_of(candidate.user_id);
				r.formats        = display::resolve(prefs.order, prefs.clock_24h, "");

				// 0 means uncapped: the digest's own entry cap decides what is
				// listed, and the count in its subject line must be the true
				// number of unread things, not the number that fit.
				for(const auto& n: tasks_store.unread_for(candidate.user_id, 0))
				{
					mail::digest_item d;
					d.task_id    = n.task_id;
					d.task_title = n.task_title;
					// The SAME resolution the notifications list, the badge and
					// the comment thread all use, so a name in a digest never
					// disagrees with the name on the screen it links to.
					d.actor_name  = auth::display_name_for(users, n.actor_id);
					d.kind        = digest_verb(n.kind);
					d.occurred_at = n.occurred_at;
					r.items.push_back(d);
				}

				out.push_back(std::move(r));
			}
			catch(const std::exception& e)
			{
				std::cerr << "tasks: task digest for one recipient failed: " << e.what() << "\n";
			}
		}
		return out;
	}
} // namespace tasks
