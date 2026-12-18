#include "tasks_shell.hpp"

#include <algorithm>
#include <functional>

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include "attendance/team_clock.hpp"
#include "tasks/archive_form.hpp"
#include "tasks/archive_view.hpp"
#include "tasks/board_view.hpp"
#include "tasks/copy_task_form.hpp"
#include "tasks/new_task_form.hpp"
#include "tasks/notifications_view.hpp"
#include "tasks/permissions.hpp"
#include "tasks/settings_view.hpp"
#include "tasks/task_editor.hpp"
#include "tasks/timeline_view.hpp"

#include "text.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// The bell's refresh, copied out of ctx (a stack local gone when the
		// render returns) for a screen whose marks must reach the bell.
		std::function<void()> follow_marks_of(const render_context& ctx)
		{
			return [refresh = ctx.refresh_notifications] {
				if(refresh)
				{
					refresh();
				}
			};
		}
	} // namespace

	tasks_shell::tasks_shell(screen active, const std::string& title, bool can_manage)
	{
		setStyleClass("tasks-shell");

		// An empty title is a screen that draws its own <h1>: the task page,
		// whose heading is the task's title and follows a save.
		if(!title.empty())
		{
			auto* const heading_row = addNew<Wt::WContainerWidget>();
			heading_row->setStyleClass("tasks-heading-row");
			auto* const heading = heading_row->addNew<Wt::WText>();
			heading->setInline(false);
			heading->setHtmlTagName("h1");
			// Plain BEFORE setText: WText sanitises inside setText() against
			// whatever format is current at that instant, so the reverse
			// order escapes nothing.
			ui::set_plain_text(heading, title);
			m_heading         = heading;
			m_heading_actions = heading_row->addNew<Wt::WContainerWidget>();
			m_heading_actions->setStyleClass("tasks-heading-actions");
		}

		auto* const nav = addNew<Wt::WContainerWidget>();
		nav->setHtmlTagName("nav");
		nav->setStyleClass("tasks-nav");
		nav->setAttributeValue("aria-label", "Task board sections");

		auto* const list = nav->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& info: tasks_screens)
		{
			if(info.requires_manage && !can_manage)
			{
				continue;
			}
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			const std::string label{info.label};

			// A page link, never an InternalPath one: in a session without
			// cookies that carries this tab's ?wtd=, and a tab opened from it
			// is refused (403). The admin tab bar's rule.
			auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(std::string{info.path}), label);
			// A plain click changes the screen in this session, in place,
			// keeping the page's scroll and focus on this tab (its id is
			// stable, so the rebuilt nav's copy is the one focused);
			// a modified click and a visitor without JavaScript follow the
			// href (ui::in_session).
			link->setId("tasks-tab-" + text::to_lower(info.label));
			ui::in_session(link, std::string{info.path});
			// The same string as the link's text: _tasks.scss reserves the
			// bold width with a hidden ::after copying it, so a tab bolding
			// on hover does not push its neighbours along.
			link->setAttributeValue("data-label", Wt::WString::fromUTF8(label));
			if(info.id == active)
			{
				link->setStyleClass("is-active");
				// aria-current, not a class alone: the styling says "here" to
				// a sighted user and nothing at all to anyone else.
				link->setAttributeValue("aria-current", "page");
			}
		}

		m_body = addNew<Wt::WContainerWidget>();
		m_body->setStyleClass("tasks-body");
	}

	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx,
	                                                 const comment_prefill& prefill)
	{
		const auto* const info  = find_screen(path);
		const auto        perms = permissions_for(ctx.session.capabilities, ctx.tasks_store.settings());
		// What a mark made on the screen after this render runs (the quick
		// look's): the bell's count and list. A copy of the callback, never
		// `ctx` (a stack local gone when this render returns).
		const auto follow_marks = follow_marks_of(ctx);
		// The sign-in re-check every screen's presses run first
		// (ui::actor_check): what it reads, not ctx.session.capabilities as
		// it stood at this render, is what a press is judged by.
		const auto check = ui::make_actor_check(ctx);

		// The board, filtered or not: /tasks, /tasks/mine, /tasks/type/3 …
		// (board_filter_from). Before the task-id branch; a filter segment is
		// never numeric, so the two cannot collide.
		if(const auto filter = board_filter_from(path); filter.has_value())
		{
			auto          shell = std::make_unique<tasks_shell>(screen::board, "Task board", perms.manage_settings);
			board_options options;
			options.filter         = *filter;
			options.formats        = ctx.formats;
			options.zone           = attendance::team_zone().value_or(nullptr);
			options.header_actions = shell->heading_actions();
			options.heading        = shell->heading();
			// For the quick look's editor, as the task page passes them.
			options.media_dir = ctx.media_dir;
			options.site_url  = ctx.site_url;
			// The quick look marks its task read, as the task page does.
			options.on_viewed = follow_marks;
			// ctx.users itself: the board keeps the reference to name the
			// people on its cards, and ctx is the stack local that dies when
			// this render returns.
			auto* const board = shell->body()->addNew<board_view>(
			  ctx.tasks_store, ctx.users, perms, ctx.session.capabilities, check, ctx.session.user_id, options);
			// Updated in place on each tick (the dynamic updates spec).
			if(ctx.show_live)
			{
				ctx.show_live(board);
			}
			return shell;
		}

		// The new-task form as a page, for a browser without JavaScript. The
		// site's 404 for anyone who may not create tasks, as the settings
		// screen is for anyone who may not manage them.
		if(const auto route = new_task_route_from(path); route.has_value())
		{
			if(!perms.create_tasks)
			{
				return nullptr;
			}
			auto shell = std::make_unique<tasks_shell>(screen::board, "New task", perms.manage_settings);
			shell->body()->addNew<new_task_page>(new_task_context{.db           = ctx.tasks_store,
			                                                      .users        = ctx.users,
			                                                      .capabilities = ctx.session.capabilities,
			                                                      .check        = check,
			                                                      .viewer_id    = ctx.session.user_id},
			                                     route->column);
			return shell;
		}

		if(info != nullptr && info->id == screen::settings)
		{
			// The one screen a member may not reach. tasks_screens'
			// requires_manage only hides the sub-nav link (tasks_shell's
			// constructor, above) — it is this check that actually refuses
			// the URL, the same way find_screen()'s header comment says
			// this route must: the site's 404, not a 403 and not a
			// sign-in prompt, so an unauthorised viewer learns nothing
			// about what the surface even is.
			if(!perms.manage_settings)
			{
				return nullptr;
			}
			auto shell = std::make_unique<tasks_shell>(screen::settings, "Task board settings", perms.manage_settings);
			shell->body()->addNew<settings_view>(
			  ctx.tasks_store, check, ctx.session.user_id,
			  // Captures the address of the LONG-LIVED object ctx.users
			  // refers to (northtown_app::m_users, alive for the whole
			  // session), never `ctx` itself — `ctx` is a stack local built
			  // fresh per request (render_context.hpp's own comment: "lives
			  // only for the duration of the render") and is gone by the
			  // time a coach presses Save a second time. This lambda is
			  // stored as settings_view::m_resolve_actor, a widget member
			  // that outlives this render, so capturing `&ctx` here would be
			  // a dangling reference the first time the audit log rebuilds
			  // after construction. Mirrors history_view.cpp's find_user_by_id
			  // lookup (the same actor-id-to-display-name pattern), which
			  // reaches m_users the same way, through a member the widget
			  // itself is long-lived enough to hold.
			  [users = &ctx.users](long long actor_id) -> std::optional<std::string> {
				  const auto user = users->find_user_by_id(actor_id);
				  return user.has_value() ? std::optional<std::string>{user->display_name} : std::nullopt;
			  },
			  ctx.formats, attendance::team_zone().value_or(nullptr));
			// settings_view turns a nullopt from that lambda into
			// auth::removed_member_name, the same words every other screen
			// shows — see auth/display_name.hpp.
			return shell;
		}

		// A task type's Add, Edit and Delete without JavaScript: the settings
		// popup's bodies as pages. The settings screen's own gate, and the
		// site's 404 for a type that does not exist.
		if(const auto route = type_route_from(path); route.has_value())
		{
			if(!perms.manage_settings)
			{
				return nullptr;
			}
			if(route->action != type_route::add &&
			   std::ranges::none_of(ctx.tasks_store.list_types(),
			                        [id = route->id](const task_type_entry& t) { return t.id == id; }))
			{
				return nullptr;
			}
			const char* const title = route->action == type_route::add    ? "Add a type"
			                          : route->action == type_route::edit ? "Edit type"
			                                                              : "Delete this type?";
			auto              shell = std::make_unique<tasks_shell>(screen::settings, title, perms.manage_settings);
			if(route->action == type_route::remove)
			{
				shell->body()->addNew<delete_type_page>(ctx.tasks_store, check, route->id);
			}
			else
			{
				shell->body()->addNew<type_page>(ctx.tasks_store, check,
				                                 route->action == type_route::add ? std::nullopt
				                                                                  : std::optional<long long>{route->id});
			}
			return shell;
		}

		// The timeline, in any of its views: /tasks/timeline[/mine |
		// /unassigned | /person/<id>][/from/<date>][/days/<n>]
		// (timeline_spec_from). Any other spelling under it is the 404.
		if(const auto spec = timeline_spec_from(path); spec.has_value())
		{
			// A person view only for someone who holds use_task_board now,
			// the select's own list: any other id (a parent, one that never
			// existed or no longer resolves) is the 404, so the path cannot be
			// walked through ids to read names that list withholds.
			if(spec->filter.who == timeline_filter::person)
			{
				const auto holders = ctx.users.list_users_with_capability(auth::actor::user(ctx.session.user_id),
				                                                          auth::capability::use_task_board);
				if(std::ranges::none_of(
				     holders, [id = spec->filter.person_id](const auth::capability_holder& h) { return h.id == id; }))
				{
					return nullptr;
				}
			}
			auto             shell = std::make_unique<tasks_shell>(screen::timeline, "Timeline", perms.manage_settings);
			timeline_options options;
			options.spec    = *spec;
			options.formats = ctx.formats;
			// Today, and the default window's Monday, in the team's zone.
			options.zone = attendance::team_zone().value_or(nullptr);
			// For the quick look's editor, as the task page passes them.
			options.media_dir = ctx.media_dir;
			options.site_url  = ctx.site_url;
			// The quick look marks its task read, as the task page does.
			options.on_viewed = follow_marks;
			// ctx.users itself: the view keeps the reference, and ctx is the
			// stack local that dies when this render returns.
			shell->body()->addNew<timeline_view>(ctx.tasks_store, ctx.users, check, ctx.session.user_id,
			                                     std::move(options));
			return shell;
		}

		// The Archive, searched or not: /tasks/archive, /tasks/archive/find/<q>
		// (archive_query_from); anything else under it is the 404.
		if(const auto query = archive_query_from(path); query.has_value())
		{
			auto shell = std::make_unique<tasks_shell>(screen::archive, "Archive", perms.manage_settings);
			// No permissions or capabilities to pass through, exactly as the
			// timeline above: the route-level
			// use_task_board check this function's caller already applies is
			// all the gating this screen needs (requires_manage is false in
			// tasks_screens — see its comment there), and the screen carries
			// no write controls for a permission to govern.
			shell->body()->addNew<archive_view>(ctx.tasks_store, ctx.users, check, *query);
			return shell;
		}

		// "Archive this task…" without JavaScript: the popup's body as a
		// page. The site's 404 for anyone who may not archive, as Settings is
		// for anyone who may not manage the board.
		if(const auto task_id = archive_task_id_from_path(path); task_id != 0)
		{
			// A review task is archived only with its draft: its page is as
			// unreachable as the board's menu makes it.
			const auto task = ctx.tasks_store.find_task(task_id);
			if(!perms.archive_tasks || !task.has_value() || task->review.has_value())
			{
				return nullptr;
			}
			auto shell = std::make_unique<tasks_shell>(screen::board, "Archive this task?", perms.manage_settings);
			shell->body()->addNew<archive_task_page>(ctx.tasks_store, ctx.users, task_id, check, ctx.session.user_id,
			                                         ctx.site_url);
			return shell;
		}

		// "Copy…" without JavaScript: the popup's form as a page. The site's
		// 404 for anyone who may not create tasks, a missing task, and a
		// review task, which is never copied (its menu offers no Copy…).
		if(const auto task_id = copy_task_id_from_path(path); task_id != 0)
		{
			const auto task = ctx.tasks_store.find_task(task_id);
			if(!perms.create_tasks || !task.has_value() || task->review.has_value())
			{
				return nullptr;
			}
			auto shell = std::make_unique<tasks_shell>(screen::board, "Copy this task", perms.manage_settings);
			shell->body()->addNew<copy_task_page>(new_task_context{.db           = ctx.tasks_store,
			                                                       .users        = ctx.users,
			                                                       .capabilities = ctx.session.capabilities,
			                                                       .check        = check,
			                                                       .viewer_id    = ctx.session.user_id},
			                                      task_id);
			return shell;
		}

		// The task page: the task's own path, and the comment path drawn the
		// same with its box filled. The caller has found the task.
		const auto task_page = [&](long long task_id) -> std::pair<std::unique_ptr<tasks_shell>, task_editor*> {
			// Viewing a task reads its notifications (a row marked unread by
			// hand included), with or without JavaScript: this branch is both.
			if(ctx.tasks_store.mark_task_viewed(ctx.session.user_id, task_id) > 0)
			{
				// northtown_app::handle_path refreshed the bell BEFORE
				// dispatching here (notification_badge::set_authorized, just
				// ahead of retire_content), so it is still counting these
				// rows: refresh it again. Nothing changed, nothing to redo.
				if(ctx.refresh_notifications)
				{
					ctx.refresh_notifications();
				}
			}
			// No shell heading: the task page's <h1> is the task's title.
			auto shell = std::make_unique<tasks_shell>(screen::board, "", perms.manage_settings);
			// ctx.users itself, not ctx: the editor now stores an
			// auth::user_db& member (task_editor.hpp's class comment) to
			// resolve assignee names, and ctx is the stack local that dies
			// when this render returns — exactly the mistake that caused
			// Task 10's use-after-return.
			// task_editor now mounts the comment thread itself (its own
			// class comment explains why, alongside the Watch toggle), so
			// there is nothing more to add here.
			// The page's confirmation popup ("Revert changes…", a comment's
			// Delete), owned by the page rather than the editor: the same
			// editor in the quick look is built in an Ajax update, where Wt
			// cannot create a <dialog>, and is handed its host's.
			auto* const confirm = shell->body()->addNew<ui::confirm_popup>("task-confirm");
			auto* const editor  = shell->body()->insertWidget(
        0, std::make_unique<task_editor>(ctx.tasks_store, task_id, perms, ctx.session.capabilities, check,
			                                    ctx.session.user_id, ctx.users, ctx.media_dir, ctx.site_url, ctx.formats,
			                                    attendance::team_zone().value_or(nullptr), editor_host::page,
			                                    popup_host{}, confirm));
			// Its checklists updated in place on each tick (the dynamic
			// updates spec; live_period_ms ticks a task page every 5 s).
			if(ctx.show_live)
			{
				ctx.show_live(editor);
			}
			return {std::move(shell), editor};
		};

		// "Comment on this change": a review task's page, the box holding
		// the quote. Not a review task, a quote nobody can make, or a
		// change the submission does not have: the 404.
		if(const auto comment = task_comment_route_from(path); comment.has_value())
		{
			const auto task = ctx.tasks_store.find_task(comment->task_id);
			// A closed review (archived with its draft) is not commented on.
			if(!task.has_value() || !task->review.has_value() || task->is_archived || !prefill)
			{
				return nullptr;
			}
			const auto text = prefill(*task->review, comment->number, comment->change);
			if(!text.has_value())
			{
				return nullptr;
			}
			auto [shell, editor] = task_page(comment->task_id);
			editor->prefill_comment(*text);
			return std::move(shell);
		}

		if(const auto task_id = task_id_from_path(path); task_id != 0)
		{
			if(!ctx.tasks_store.find_task(task_id))
			{
				return nullptr; // routing turns this into the site's 404
			}
			return std::move(task_page(task_id).first);
		}

		return nullptr;
	}

	std::unique_ptr<Wt::WWidget> render_notifications_screen(const std::string& path, const render_context& ctx)
	{
		// The list, or (without JavaScript) one of its older pages,
		// /notifications/before/<id>. Anything malformed under it is the 404.
		const auto before = notifications_before_from(path);
		if(path != notifications_root && !before.has_value())
		{
			return nullptr;
		}
		// A page of its own, not a tasks screen: no sub-nav, and the view's
		// own heading is the page's one <h1>. The frame is only the page's
		// width and padding.
		auto page = std::make_unique<Wt::WContainerWidget>();
		page->setStyleClass("notifications-page");
		// No permissions or capabilities to pass through, only the sign-in
		// re-check its marks run: the route-level use_task_board check the
		// caller applies is all the gating this page needs, and every list is
		// the viewer's own. A mark updates the bell's count and list in place.
		page->addNew<notifications_view>(ctx.tasks_store, ctx.session.user_id, ctx.users, ctx.formats,
		                                 ui::make_actor_check(ctx), follow_marks_of(ctx), before.value_or(0),
		                                 ctx.attendance_notices, ctx.unseen_documents);
		return page;
	}
} // namespace tasks
