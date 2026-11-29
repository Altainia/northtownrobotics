#include "notifications_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <optional>
#include <utility>

#include "attendance/team_clock.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/date_text.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// entry.kind is one of a fixed set task_db itself writes ("commented",
		// "mentioned", or a task_event type: "created", "edited", "moved",
		// "archived", "unarchived", "assignee_purged", "blocked",
		// "unblocked", "blocker_added", "blocker_removed" — task.hpp's
		// notification_entry comment lists them) — never person-typed — but
		// the raw token is not fit to show a member, so every one of them is
		// spelled out as a verb phrase here rather than printed as-is.
		std::string verb_phrase(const std::string& kind)
		{
			if(kind == "commented")
			{
				return "commented on this task";
			}
			if(kind == "mentioned")
			{
				return "mentioned you on this task";
			}
			if(kind == "created")
			{
				return "created this task";
			}
			if(kind == "edited")
			{
				return "edited this task";
			}
			if(kind == "moved")
			{
				return "moved this task";
			}
			if(kind == "archived")
			{
				return "archived this task";
			}
			if(kind == "unarchived")
			{
				return "restored this task from the archive";
			}
			if(kind == "assignee_purged")
			{
				return "removed a departed member from this task's assignees";
			}
			if(kind == "blocked")
			{
				return "blocked this task";
			}
			if(kind == "unblocked")
			{
				return "unblocked this task";
			}
			// The link edits reach this feed too — a watcher who is told a
			// task is blocked should be able to see the link that did it in
			// the same list, rather than only the state it produced.
			if(kind == "blocker_added")
			{
				return "added a blocker to this task";
			}
			if(kind == "blocker_removed")
			{
				return "removed a blocker from this task";
			}
			// Unreachable through the fixed set above, but a raw token is
			// still nothing a screen reader should be handed if task_db ever
			// grows a kind this switch has not caught up with yet.
			return "updated this task";
		}
	} // namespace

	std::vector<notification_group> group_by_task(const std::vector<notification_entry>& newest_first)
	{
		std::vector<notification_group> groups;
		for(const auto& entry: newest_first)
		{
			const auto found = std::ranges::find(groups, entry.task_id, &notification_group::task_id);
			if(found == groups.end())
			{
				groups.push_back({.task_id = entry.task_id, .task_title = entry.task_title, .entries = {entry}});
			}
			else
			{
				found->entries.push_back(entry);
			}
		}
		return groups;
	}

	notifications_view::notifications_view(task_db& db, long long viewer_id, auth::user_db& users,
	                                       const display::date_format& formats, ui::actor_check check,
	                                       std::function<void()> on_read):
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_formats{formats},
	  m_check{std::move(check)},
	  m_on_read{std::move(on_read)}
	{
		setHtmlTagName("section");
		setStyleClass("notifications-view");
		setAttributeValue("aria-labelledby", "notifications-heading");

		// Built once, outside what rebuild() replaces: the heading is where
		// focus goes when nothing is left to mark, and the live region must
		// survive the rebuild that a mark makes, or its words go with it.
		m_heading = addNew<Wt::WText>();
		m_heading->setInline(false);
		m_heading->setHtmlTagName("h2");
		m_heading->setId("notifications-heading");
		// Focusable by script only, never in the tab order.
		m_heading->setAttributeValue("tabindex", "-1");
		ui::set_plain_text(m_heading, "Notifications");
		m_status.attach(this, "notifications-summary");
		m_status.live()->setId("notifications-live");
		m_body = addNew<Wt::WContainerWidget>();

		rebuild();
	}

	std::string notifications_view::resolve_name(long long actor_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, actor_id);
	}

	std::string notifications_view::sentence_for(const notification_entry& entry) const
	{
		return resolve_name(entry.actor_id) + " " + verb_phrase(entry.kind) + ".";
	}

	void notifications_view::rebuild()
	{
		m_body->clear();
		m_group_ids.clear();
		m_mark_buttons.clear();

		// Uncapped: this is the same computation unread_count uses (its own
		// header comment says a badge total and this list must never
		// disagree), and there is no separate paging control here to make a
		// limit meaningful.
		const auto unread = m_db.unread_for(m_viewer_id, 0);

		if(unread.empty())
		{
			// A real sentence, not a bare empty <ul> — a member with nothing
			// unread must be told so, not left staring at silence.
			auto* const empty = m_body->addNew<Wt::WText>();
			empty->setInline(false);
			empty->setHtmlTagName("p");
			empty->setId("notifications-empty");
			ui::set_plain_text(empty, "You have no unread notifications.");
			return;
		}

		auto* const mark_all = m_body->addNew<Wt::WPushButton>("Mark all as read");
		mark_all->setId("notifications-mark-all");
		mark_all->setStyleClass("button");
		mark_all->clicked().connect(this, &notifications_view::mark_all_read);

		// One group per task, because read state is per task: a Mark read
		// on each notification row cleared every row of its task at once.
		auto* const list = m_body->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("notification-groups");

		// Once per build, not per row: team_zone() locks and looks the zone up.
		const auto* const zone = attendance::team_zone().value_or(nullptr);
		for(const auto& group: group_by_task(unread))
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("notification-group");
			// A task appears once in this list, so its id is unique here.
			item->setId("notification-group-" + std::to_string(group.task_id));

			auto* const main = item->addNew<Wt::WContainerWidget>();
			main->setStyleClass("notification-group-main");

			// The task's title is the group's heading, and a real link — it
			// works with JS off and is middle-clickable, the same rule
			// board_view's cards follow — and, like theirs, a page link, so it
			// carries no ?wtd= and opens in a new tab.
			auto* const heading = main->addNew<Wt::WContainerWidget>();
			heading->setHtmlTagName("h3");
			heading->setStyleClass("notification-task-heading");
			auto* const link = heading->addNew<Wt::WAnchor>(ui::page_link(task_path(group.task_id)));
			// Format before text: a task title is person-typed.
			ui::set_plain_text(link, group.task_title);
			link->setStyleClass("notification-task-link");

			auto* const rows = main->addNew<Wt::WContainerWidget>();
			rows->setHtmlTagName("ul");
			rows->setStyleClass("notification-rows");
			for(const auto& entry: group.entries)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("li");
				auto* const detail = row->addNew<Wt::WText>();
				detail->setInline(false);
				detail->setStyleClass("notification-detail");
				// sentence_for resolves a person-typed display name — Plain
				// before setText.
				ui::set_plain_text(detail,
				                   std::format("{} {}",
				                               sentence_for(entry),
				                               ui::short_when(entry.occurred_at, m_formats,
				                                              zone)));
			}

			// Beside the group on a wide screen (_tasks.scss). The visible
			// words are short; the name starts with them and says which task
			// (WCAG 2.5.3), because a column of "Mark read" is ambiguous to
			// a screen reader moving through the list.
			auto* const mark_one = item->addNew<Wt::WPushButton>();
			ui::set_plain_text(mark_one, "Mark read");
			mark_one->setAttributeValue("aria-label", Wt::WString::fromUTF8("Mark read: " + group.task_title));
			mark_one->setStyleClass("button notification-mark-read");
			mark_one->setId("notification-mark-read-" + std::to_string(group.task_id));
			const long long task_id = group.task_id;
			const std::string title = group.task_title;
			mark_one->clicked().connect([this, task_id, title] { mark_task_read(task_id, title); });
			m_group_ids.push_back(task_id);
			m_mark_buttons[task_id] = mark_one;
		}
	}

	void notifications_view::mark_all_read()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_db.mark_all_read(m_viewer_id);
		rebuild();
		// The button went with the list: the heading, and say what happened.
		m_heading->setFocus(true);
		m_status.announce("All marked read.");
		if(m_on_read)
		{
			m_on_read();
		}
	}

	void notifications_view::mark_task_read(long long task_id, std::string title)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		// The group after this one on screen, or the one before when it was
		// last: where focus goes once this group has gone.
		std::optional<long long> next;
		if(const auto at = std::ranges::find(m_group_ids, task_id); at != m_group_ids.end())
		{
			if(std::next(at) != m_group_ids.end())
			{
				next = *std::next(at);
			}
			else if(at != m_group_ids.begin())
			{
				next = *std::prev(at);
			}
		}

		m_db.mark_task_viewed(m_viewer_id, task_id);
		rebuild();

		// The pressed button went with its group; left there, focus would
		// fall to <body>.
		if(const auto found = next.has_value() ? m_mark_buttons.find(*next) : m_mark_buttons.end();
		   found != m_mark_buttons.end())
		{
			found->second->setFocus(true);
		}
		else
		{
			m_heading->setFocus(true);
		}
		m_status.announce("Marked read: " + title + ".");
		if(m_on_read)
		{
			m_on_read();
		}
	}
} // namespace tasks
