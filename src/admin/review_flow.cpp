#include "admin/review_flow.hpp"

#include <algorithm>
#include <exception>
#include <iostream>
#include <vector>

#include "admin/draft_changes_view.hpp"
#include "admin/draft_subject.hpp"
#include "admin/live_payload.hpp"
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
			const auto subs = ctx.drafts.submissions(kind, id);
			return changes_path(kind, id_or_slug,
			                    subs.empty()
			                      ? changes_which{.of = changes_of::draft}
			                      : changes_which{.of = changes_of::submission, .number = subs.back().number});
		}

		// The draft's author: the latest submission's submitter, else whoever
		// saved the draft (one submitted before submissions were kept).
		long long author_of(const render_context& ctx, const draft_entry& draft)
		{
			const auto subs = ctx.drafts.submissions(draft.kind, draft.entity_id);
			return subs.empty() ? draft.saved_by : subs.back().submitted_by;
		}

		constexpr std::string_view task_failed =
		  "The review task on the task board could not be updated. The draft is still in Drafts waiting for review.";
	} // namespace

	std::string review_title(std::string_view label)
	{
		return "Review: " + std::string{label};
	}

	std::string review_description(std::string_view changes_path)
	{
		return "[See what this draft changes](" + std::string{changes_path} + ")\n\n" +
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
			if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
			{
				return std::nullopt;
			}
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
			const auto made = ctx.tasks_store.submit_review(review, review_title(subject->label),
			                                                review_description(changes_link(ctx, kind, id)), submitter,
			                                                watchers_for(ctx.users, submitter));
			if(!made.has_value())
			{
				std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
				          << " could not be updated (task_error " << static_cast<int>(made.error()) << ")\n";
				return std::string{task_failed};
			}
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
	                                     const std::string& note)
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
				return std::string{"There is no draft to send back."};
			}
			const auto subject = subject_of(*draft, ctx.content);
			if(!subject.has_value())
			{
				return std::string{"There is no draft to send back."};
			}
			const auto author = author_of(ctx, *draft);
			if(!ctx.users.find_user_by_id(author).has_value())
			{
				return std::string{"The person who submitted this draft no longer has an account, so it cannot be "
				                   "sent back."};
			}
			const auto coach  = ctx.session.user_id;
			const auto review = review_for(kind, id);
			// A draft submitted before reviews existed has no task: it is made
			// here, for its author.
			if(!ctx.tasks_store.review_task_for(review).has_value())
			{
				const auto made = ctx.tasks_store.submit_review(review, review_title(subject->label),
				                                                review_description(changes_link(ctx, kind, id)), coach,
				                                                watchers_for(ctx.users, author));
				if(!made.has_value())
				{
					std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
					          << " could not be made (task_error " << static_cast<int>(made.error()) << ")\n";
					return std::string{"The review task could not be made, so the draft was not sent back. Try "
					                   "again in a moment."};
				}
			}
			const auto moved = ctx.tasks_store.send_back_review(review, author, coach);
			if(!moved.has_value())
			{
				std::cerr << "admin: the review task for the " << to_string(kind) << " " << id
				          << " could not be sent back (task_error " << static_cast<int>(moved.error()) << ")\n";
				return std::string{"The review task could not be updated, so the draft was not sent back. Try "
				                   "again in a moment."};
			}
			if(!ctx.drafts.set_sent_back(kind, id, coach))
			{
				// The draft went while this ran (a publish or a discard), whose
				// close archives the task.
				return std::string{"There is no draft to send back."};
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

	void close(const render_context& ctx, entity_kind kind, long long id, std::string_view reason)
	{
		try
		{
			if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			const auto review = review_for(kind, id);
			if(!ctx.tasks_store.review_task_for(review).has_value())
			{
				return;
			}
			const auto closed = ctx.tasks_store.close_review(review, std::string{reason}, ctx.session.user_id);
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
					if(author != ctx.session.user_id && user.has_value() &&
					   !auth::can(auth::capabilities_for(user->user_role), auth::capability::administer_site))
					{
						out.send_back_to = user->display_name;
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
