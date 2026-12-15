#include "admin/review_flow.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <vector>

#include "admin/draft_changes_view.hpp"
#include "admin/draft_subject.hpp"
#include "admin/live_payload.hpp"
#include "admin/review_comment.hpp"
#include "admin/revocation.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/board_roster.hpp"
#include "tasks/review_link.hpp"
#include "text.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	namespace
	{
		tasks::review_of review_for(entity_kind kind, long long id)
		{
			return tasks::review_of{std::string{to_string(kind)}, id};
		}

		// The account holds administer_site by its role now (the one way it
		// can: no per-person grant gives it).
		bool is_coach(auth::user_db& users, long long user_id)
		{
			const auto user = users.find_user_by_id(user_id);
			return user.has_value() &&
			       auth::can(auth::capabilities_for(user->user_role), auth::capability::administer_site);
		}

		// The author and every account holding administer_site and
		// use_task_board, once each.
		std::vector<long long> watchers_for(auth::user_db& users, long long author)
		{
			std::vector<long long> out{author};
			const auto board = users.list_users_with_capability(auth::actor::system(), auth::capability::use_task_board);
			for(const auto& coach:
			    users.list_users_with_capability(auth::actor::system(), auth::capability::administer_site))
			{
				const bool on_board = std::ranges::any_of(board, [&](const auto& h) { return h.id == coach.id; });
				if(on_board && !std::ranges::contains(out, coach.id))
				{
					out.push_back(coach.id);
				}
			}
			return out;
		}

		// The address the description links: the latest submission's view,
		// else the draft's. Empty for an item that is gone.
		std::string changes_link(const render_context& ctx, entity_kind kind, long long id)
		{
			std::string id_or_slug = std::to_string(id);
			if(kind == entity_kind::page)
			{
				const auto page = ctx.content.find_page_by_id(id);
				if(!page.has_value())
				{
					return {};
				}
				id_or_slug = page->slug;
			}
			const auto latest = ctx.drafts.latest_submission_info(kind, id);
			return changes_path(kind, id_or_slug,
			                    latest.has_value()
			                      ? changes_which{.of = changes_of::submission, .number = latest->number}
			                      : changes_which{.of = changes_of::draft});
		}

		// The draft's author: the latest submission's submitter, else whoever
		// saved the draft (one submitted before submissions were kept).
		long long author_of(const render_context& ctx, const draft_entry& draft)
		{
			const auto latest = ctx.drafts.latest_submission_info(draft.kind, draft.entity_id);
			return latest.has_value() ? latest->submitted_by : draft.saved_by;
		}

		// A draft may be sent back only to someone who can take it up: an
		// account whose session would hold use_task_board and draft_content
		// now (the role's set with its grants OR-ed in, as a sign-in builds
		// it), and not administer_site (a coach's own work is never sent
		// back). A parent who drafted before the auth v2 migration, or a
		// student whose grant or role was taken away, is not.
		bool may_be_sent_back_to(auth::user_db& users, long long author)
		{
			const auto caps = users.session_capabilities_of(author);
			return caps.has_value() && auth::can(*caps, auth::capability::use_task_board) &&
			       auth::can(*caps, auth::capability::draft_content) &&
			       !auth::can(*caps, auth::capability::administer_site);
		}

		constexpr std::string_view cannot_draft = "The person who submitted this draft can no longer draft.";

		constexpr std::string_view task_failed =
		  "The review task on the task board could not be updated. The draft is still in Drafts waiting for review.";

		constexpr std::string_view no_draft = "There is no draft to send back.";

		constexpr std::string_view draft_changed = "The draft changed since you opened it. Nothing was sent back.";

		// Asked after the review task was written: when the draft went
		// meanwhile (a Publish, Discard draft or delete in another session,
		// whose own close ran before the task existed or was moved), the
		// task is archived here, so no live review outlives its draft.
		// "Deleted" when the item went too; else "Draft discarded" (a publish
		// cannot be told from a discard from here). True when it was gone.
		bool close_if_draft_gone(const render_context& ctx, entity_kind kind, long long id, long long actor)
		{
			if(ctx.drafts.find(kind, id).has_value())
			{
				return false;
			}
			bool item_gone = false;
			try
			{
				item_gone = !live_payload(ctx, kind, id).has_value();
			}
			catch(...)
			{
				item_gone = false;
			}
			close(ctx, kind, id, item_gone ? review_reason_deleted : review_reason_discarded, actor);
			return true;
		}
	} // namespace

	std::string review_title(std::string_view label)
	{
		return "Review: " + std::string{label};
	}

	std::string review_description(std::string_view site_url, std::string_view changes_path)
	{
		return "[See what this draft changes](" + site_link(site_url, changes_path) + ")\n\n" +
		       std::string{review_access_note};
	}

	std::optional<submission_record> submission_for(const render_context& ctx, entity_kind kind, long long id,
	                                                const draft_payload& payload)
	{
		try
		{
			auto live = live_payload(ctx, kind, id, &payload);
			if(!live.has_value())
			{
				return std::nullopt;
			}
			return submission_record{.live = std::move(*live), .submitter = ctx.session.user_id};
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: the live " << to_string(kind) << " " << id
			          << " could not be read for its submission: " << e.what() << "\n";
		}
		catch(...)
		{
			std::cerr << "admin: the live " << to_string(kind) << " " << id << " could not be read for its submission\n";
		}
		return std::nullopt;
	}

	std::optional<std::string> after_submit(const render_context& ctx, entity_kind kind, long long id,
	                                        long long submitter)
	{
		try
		{
			// No re-check of the sign-in here: the caller ran one moments
			// before its Submit, and a sign-out found here could not stop
			// the caller's own announce (CLAUDE.md, "returns at once").
			const auto draft = ctx.drafts.find(kind, id);
			if(!draft.has_value())
			{
				return std::nullopt;
			}
			// An item deleted meanwhile: its draft is nobody's to review.
			const auto subject = subject_of(*draft, ctx.content);
			if(!subject.has_value())
			{
				return std::nullopt;
			}
			const auto review = review_for(kind, id);
			// A coach's own work makes no review task; a review already open
			// (a student's, sent back) moves back to Review with it.
			if(is_coach(ctx.users, submitter) && !ctx.tasks_store.review_task_for(review).has_value())
			{
				return std::nullopt;
			}
			if(testing::review_before_task_write)
			{
				testing::review_before_task_write();
			}
			const auto made = ctx.tasks_store.submit_review(
			  review, review_title(subject->label), review_description(ctx.site_url, changes_link(ctx, kind, id)),
			  submitter, watchers_for(ctx.users, submitter));
			if(!made.has_value())
			{
				std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
				          << " could not be updated (task_error " << static_cast<int>(made.error()) << ")\n";
				return std::string{task_failed};
			}
			close_if_draft_gone(ctx, kind, id, submitter);
			return std::nullopt;
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
			          << " could not be updated: " << e.what() << "\n";
		}
		catch(...)
		{
			std::cerr << "admin: the review task for the " << to_string(kind) << " " << id << " could not be updated\n";
		}
		return std::string{task_failed};
	}

	std::optional<std::string> send_back(const render_context& ctx, entity_kind kind, long long id,
	                                     const std::string& note, int draft_version)
	{
		try
		{
			if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
			{
				return std::string{};
			}
			if(!auth::can(ctx.session.capabilities, auth::capability::administer_site))
			{
				return std::string{"Only a coach can send a draft back."};
			}
			const auto draft = ctx.drafts.find(kind, id);
			if(!draft.has_value())
			{
				return std::string{no_draft};
			}
			const auto subject = subject_of(*draft, ctx.content);
			if(!subject.has_value())
			{
				return std::string{no_draft};
			}
			if(draft->version != draft_version)
			{
				return std::string{draft_changed};
			}
			const auto author = author_of(ctx, *draft);
			if(!ctx.users.find_user_by_id(author).has_value())
			{
				return std::string{"The person who submitted this draft no longer has an account, so it cannot be "
				                   "sent back."};
			}
			if(!may_be_sent_back_to(ctx.users, author))
			{
				return std::string{cannot_draft};
			}
			const auto coach  = ctx.session.user_id;
			const auto review = review_for(kind, id);
			// The mark first: no draft to mark (gone since the check) touches
			// no task. A task step that fails then puts the mark back.
			const auto prior     = ctx.drafts.sent_back_of(kind, id);
			const auto marked_at = Wt::WDateTime::currentDateTime();
			switch(ctx.drafts.set_sent_back(kind, id, coach, draft_version, marked_at))
			{
			case sent_back_write::marked:
				break;
			case sent_back_write::changed:
				return std::string{draft_changed};
			case sent_back_write::no_draft:
				return std::string{no_draft};
			case sent_back_write::failed:
				return std::string{"The draft could not be sent back. Try again in a moment."};
			}
			// As it was: the earlier sender and time, and only over the
			// version just marked; with no earlier mark, only this press's own
			// is taken away. A Submit or discard since has cleared every mark
			// already, which is nothing to put back.
			const auto put_mark_back = [&] {
				if(!prior.has_value())
				{
					if(!ctx.drafts.unmark_sent_back(kind, id, sent_back{.by = coach, .at = marked_at}))
					{
						std::cerr << "admin: the sent-back mark of the " << to_string(kind) << " " << id
						          << " could not be taken away\n";
					}
					return;
				}
				switch(ctx.drafts.set_sent_back(kind, id, prior->by, draft_version, prior->at))
				{
				case sent_back_write::marked:
				case sent_back_write::changed:
				case sent_back_write::no_draft:
					break;
				case sent_back_write::failed:
					std::cerr << "admin: the sent-back mark of the " << to_string(kind) << " " << id
					          << " could not be put back\n";
					break;
				}
			};
			// Asked under the task write's lock: the draft the coach marked is
			// still the draft (a Submit since would leave the task In progress
			// over a draft in Review).
			const auto still_current = [&] {
				const auto now = ctx.drafts.find(kind, id);
				return now.has_value() && now->version == draft_version;
			};
			// The task step; one that throws puts the mark back too.
			std::expected<tasks::task_entry, tasks::task_error> moved = std::unexpected{tasks::task_error::not_found};
			try
			{
				if(testing::review_before_task_write)
				{
					testing::review_before_task_write();
				}
				// A draft submitted before reviews existed has no task: it is made
				// here, for its author.
				if(!ctx.tasks_store.review_task_for(review).has_value())
				{
					const auto made = ctx.tasks_store.submit_review(
					  review, review_title(subject->label), review_description(ctx.site_url, changes_link(ctx, kind, id)),
					  coach, watchers_for(ctx.users, author));
					if(!made.has_value())
					{
						std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
						          << " could not be made (task_error " << static_cast<int>(made.error()) << ")\n";
						put_mark_back();
						return std::string{"The review task could not be made, so the draft was not sent back. Try "
						                   "again in a moment."};
					}
				}
				moved = ctx.tasks_store.send_back_review(review, author, coach, still_current);
				if(!moved.has_value() && moved.error() == tasks::task_error::stale)
				{
					// Nothing moved. The draft went: its task is archived as a
					// discard's would be. Else it was submitted again, and the
					// Submit has put the task in Review.
					put_mark_back();
					if(close_if_draft_gone(ctx, kind, id, coach))
					{
						return std::string{no_draft};
					}
					return std::string{draft_changed};
				}
				if(!moved.has_value())
				{
					std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
					          << " could not be sent back (task_error " << static_cast<int>(moved.error()) << ")\n";
					put_mark_back();
					return std::string{"The review task could not be updated, so the draft was not sent back. Try "
					                   "again in a moment."};
				}
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
				          << " could not be sent back: " << e.what() << "\n";
				put_mark_back();
				return std::string{"The review task could not be updated, so the draft was not sent back. Try "
				                   "again in a moment."};
			}
			// The draft went while the task moved: the task is archived rather
			// than left In progress for nothing.
			if(close_if_draft_gone(ctx, kind, id, coach))
			{
				return std::string{no_draft};
			}
			if(!text::is_blank(note))
			{
				if(ctx.tasks_store.post_comment(moved->id, coach, note, tasks::board_roster(ctx.users, coach)) == 0)
				{
					std::cerr << "admin: the note sending back the " << to_string(kind) << " " << id
					          << " could not be posted\n";
				}
			}
			return std::nullopt;
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: sending back the " << to_string(kind) << " " << id << " failed: " << e.what() << "\n";
		}
		catch(...)
		{
			std::cerr << "admin: sending back the " << to_string(kind) << " " << id << " failed\n";
		}
		return std::string{"The draft could not be sent back. Try again in a moment."};
	}

	void close(const render_context& ctx, entity_kind kind, long long id, std::string_view reason, long long actor)
	{
		try
		{
			// No re-check of the sign-in: the caller's write has committed, and
			// the task follows it whoever is signed in now.
			const auto review = review_for(kind, id);
			if(!ctx.tasks_store.review_task_for(review).has_value())
			{
				return;
			}
			const auto closed = ctx.tasks_store.close_review(review, std::string{reason}, actor);
			if(!closed.has_value() && closed.error() != tasks::task_error::not_found)
			{
				std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
				          << " could not be archived (task_error " << static_cast<int>(closed.error()) << ")\n";
			}
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
			          << " could not be archived: " << e.what() << "\n";
		}
		catch(...)
		{
			std::cerr << "admin: the review task for the " << to_string(kind) << " " << id << " could not be archived\n";
		}
	}

	review_state review_state_of(const render_context& ctx, entity_kind kind, long long id, bool has_draft)
	{
		review_state out;
		if(!has_draft)
		{
			return out;
		}
		try
		{
			if(const auto sent = ctx.drafts.sent_back_of(kind, id); sent.has_value())
			{
				out.sent_back_by = auth::display_name_for(ctx.users, sent->by);
				if(const auto task = ctx.tasks_store.review_task_for(review_for(kind, id)); task.has_value())
				{
					out.task_id = task->id;
				}
			}
			if(auth::can(ctx.session.capabilities, auth::capability::administer_site))
			{
				if(const auto draft = ctx.drafts.find(kind, id); draft.has_value())
				{
					const auto author = author_of(ctx, *draft);
					const auto user   = ctx.users.find_user_by_id(author);
					if(author != ctx.session.user_id && user.has_value())
					{
						if(may_be_sent_back_to(ctx.users, author))
						{
							out.send_back_to = user->display_name;
						}
						else if(!is_coach(ctx.users, author))
						{
							out.cannot_send_back_to = user->display_name;
						}
					}
				}
			}
		}
		catch(const std::exception& e)
		{
			std::cerr << "admin: the review state of the " << to_string(kind) << " " << id
			          << " could not be read: " << e.what() << "\n";
		}
		return out;
	}
} // namespace admin
