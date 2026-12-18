#include "notifications_view.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLabel.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <iterator>
#include <memory>
#include <utility>

#include "attendance/team_clock.hpp"
#include "paths.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/document_notice.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// Rows per page: the first load, and each "Show older notifications".
		constexpr std::size_t page_size = 50;

		// The phrase with the task's title where it says "this task": a row's
		// button is named for its row (WCAG 2.5.3), and a column of
		// "Mark read: Ana Ortiz edited this task" says nothing about which.
		std::string naming_the_task(std::string phrase, const std::string& title)
		{
			constexpr std::string_view this_task = "this task";
			if(const auto at = phrase.find(this_task); at != std::string::npos)
			{
				phrase.replace(at, this_task.size(), title);
			}
			return phrase;
		}
	} // namespace

	// entry.kind is one of a fixed set task_db itself writes ("commented",
	// "mentioned", "comment_edited", "comment_deleted", "assigned", "unassigned", or a task_event type:
	// "created", "edited", "moved", "archived", "unarchived",
	// "assignee_purged", "blocked", "unblocked", "blocker_added",
	// "blocker_removed", "attachment_removed"; and "review_submitted", a review
	// task's first submit) — never person-typed — but the raw
	// token is not fit to show a member, so every one of them is spelled out
	// as a verb phrase here rather than printed as-is.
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
		// Written for the comment's author, whether or not they watch.
		if(kind == "comment_edited")
		{
			return "edited your comment";
		}
		if(kind == "comment_deleted")
		{
			return "deleted your comment";
		}
		// Written for the person themselves, whether or not they watch.
		if(kind == "assigned")
		{
			return "assigned you to this task";
		}
		if(kind == "unassigned")
		{
			return "removed you from this task";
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
		// The link edits reach this feed too — a watcher who is told a task
		// is blocked should be able to see the link that did it in the same
		// list, rather than only the state it produced.
		if(kind == "blocker_added")
		{
			return "added a blocker to this task";
		}
		if(kind == "blocker_removed")
		{
			return "removed a blocker from this task";
		}
		if(kind == "attachment_removed")
		{
			return "removed an attachment from this task";
		}
		// A review task's first Submit for review, told to its watchers (the
		// coaches): its "created" event notifies nobody.
		if(kind == "review_submitted")
		{
			return "submitted this task for review";
		}
		// Unreachable through the fixed set above, but a raw token is still
		// nothing a screen reader should be handed if task_db ever grows a
		// kind this chain has not caught up with yet. digest_source.cpp's
		// digest_verb keeps the identical fallback.
		return "updated this task";
	}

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
	                                       std::function<void()> on_read, long long before_id,
	                                       std::function<std::vector<attendance_notice>()> attendance,
	                                       std::function<std::size_t()>                    unseen_documents):
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_formats{formats},
	  m_check{std::move(check)},
	  m_on_read{std::move(on_read)},
	  m_attendance{std::move(attendance)},
	  m_unseen_documents{std::move(unseen_documents)},
	  m_before_id{before_id > 0 ? before_id : 0},
	  m_show_read{db.prefs_for(viewer_id).show_read_notifications}
	{
		setHtmlTagName("section");
		setStyleClass("notifications-view");
		setAttributeValue("aria-labelledby", "notifications-heading");

		// Built once, outside what rebuild() replaces: the heading is where
		// focus goes when nothing is left to mark, the toggle keeps the focus
		// it was pressed with, and the live region must survive the rebuild
		// that a press makes, or its words go with it.
		m_heading = addNew<Wt::WText>();
		m_heading->setInline(false);
		// The page's one <h1>: notifications are a page of their own
		// (render_notifications_screen), with no frame drawing a heading.
		m_heading->setHtmlTagName("h1");
		m_heading->setId("notifications-heading");
		// Focusable by script only, never in the tab order.
		m_heading->setAttributeValue("tabindex", "-1");
		ui::set_plain_text(m_heading, "Notifications");

		// "Show read notifications": saved as it changes with JavaScript,
		// with its own Save without (My account's card pattern,
		// members_section.cpp's add_card_save). A ui::form_switch, so a
		// no-JavaScript untick is an untick.
		auto* const controls = addNew<Wt::WContainerWidget>();
		controls->setStyleClass("notifications-controls");
		auto* const toggle_row = controls->addNew<Wt::WContainerWidget>();
		toggle_row->setStyleClass("notifications-toggle");
		m_show_read_box =
		  ui::add_switch(toggle_row, "notifications-show-read", "Show read notifications", m_show_read);
		m_show_read_box->changed().connect([this] { save_show_read(false); });
		controls->addNew<ui::scripted_slot>([](Wt::WContainerWidget*) {},
		                                    [this](Wt::WContainerWidget* slot) {
			                                    auto* const save =
			                                      ui::add_button(slot, "Save", ui::button_kind::secondary,
			                                                     "notifications-show-read-save");
			                                    save->addStyleClass("script-needed");
			                                    save->clicked().connect([this] { save_show_read(true); });
		                                    });

		m_status.attach(this, "notifications-summary");
		m_body = addNew<Wt::WContainerWidget>();

		rebuild();
	}

	std::string notifications_view::resolve_name(long long actor_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, actor_id);
	}

	std::vector<notification_entry> notifications_view::load_rows()
	{
		if(m_floor != 0)
		{
			// Every row from the page's start down to the oldest one loaded,
			// a page at a time: a mark's rebuild keeps what was shown, rows
			// marked away included, rather than dropping back to 50.
			std::vector<notification_entry> out;
			long long                       below = m_before_id;
			bool                            done  = false;
			while(!done)
			{
				const auto page = m_db.notifications_for(m_viewer_id, m_show_read, below, page_size);
				for(const auto& row: page)
				{
					if(row.id < m_floor)
					{
						done = true;
						break;
					}
					out.push_back(row);
				}
				if(page.size() < page_size)
				{
					done = true;
				}
				else if(!done)
				{
					below = page.back().id;
				}
			}
			if(!out.empty())
			{
				return out;
			}
			// Everything loaded has gone: start again from the first page,
			// which may still have older rows to show.
		}
		auto first = m_db.notifications_for(m_viewer_id, m_show_read, m_before_id, page_size);
		m_floor    = first.empty() ? 0 : first.back().id;
		return first;
	}

	bool notifications_view::add_notices()
	{
		if(m_before_id != 0)
		{
			return false;
		}
		const auto attendance = m_attendance ? m_attendance() : std::vector<attendance_notice>{};
		const auto documents  = m_unseen_documents ? m_unseen_documents() : std::size_t{0};
		if(attendance.empty() && documents == 0)
		{
			return false;
		}

		auto* const list = m_body->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("notification-groups notification-notices");

		// A group like a task's: an h2, then its rows. The bell's words and
		// links (attendance::bell_notices, document_notice_sentence), and no
		// mark: each goes as it does from the bell, the day viewed or
		// corrected, or /documents opened.
		const auto add_group = [list](const std::string& id_stem, const std::string& title) {
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("notification-group");
			item->setId("notifications-" + id_stem);
			auto* const heading = ui::add_heading(item, "h2", title, "notification-task-heading");
			heading->setId("notifications-" + id_stem + "-heading");
			auto* const rows = item->addNew<Wt::WContainerWidget>();
			rows->setHtmlTagName("ul");
			rows->setStyleClass("notification-rows");
			return rows;
		};
		const auto add_row = [](Wt::WContainerWidget* rows, Wt::WLink target, const std::string& id,
		                        const std::string& sentence) {
			auto* const row = rows->addNew<Wt::WContainerWidget>();
			row->setHtmlTagName("li");
			row->setStyleClass("notification-row notification-notice");
			auto* const link = row->addNew<Wt::WAnchor>(std::move(target));
			link->setId(id);
			ui::set_plain_text(link, sentence);
		};

		if(!attendance.empty())
		{
			auto* const rows = add_group("attendance", "Attendance");
			for(const auto& notice: attendance)
			{
				// A plain URL, as in the bell: the fragment is the day's anchor
				// on the record, which an internal path cannot carry.
				add_row(rows, Wt::WLink(Wt::LinkType::Url, notice.href), "notifications-attendance-" + notice.date_iso,
				        notice.sentence);
			}
		}
		if(documents > 0)
		{
			auto* const rows = add_group("documents", "Documents");
			add_row(rows, ui::page_link(std::string{paths::documents_path}), "notifications-documents-row",
			        document_notice_sentence(documents));
		}
		return true;
	}

	void notifications_view::rebuild()
	{
		m_body->clear();
		m_row_ids.clear();
		// The box shows what the list is built from. Without JavaScript every
		// press posts the whole form, so a box ticked and not saved arrives
		// with a row's Mark read; left alone, it would sit ticked over a list
		// of unread rows only. With JavaScript it already matches (changed()
		// saves).
		m_show_read_box->setChecked(m_show_read);

		const auto rows   = load_rows();
		const auto unread = m_db.unread_count(m_viewer_id);

		// The notices first: the page starts with what the bell holds that is
		// not a task notification.
		const bool notices = add_notices();

		if(m_before_id != 0)
		{
			// An older page (no JavaScript): the way back to the top.
			auto* const newest = m_body->addNew<Wt::WAnchor>(ui::page_link(std::string{notifications_root}));
			newest->setId("notifications-newest");
			newest->setStyleClass("notifications-newest");
			ui::set_plain_text(newest, "Show the newest notifications");
		}

		if(unread > 0)
		{
			// Whenever anything is unread, loaded or not.
			auto* const mark_all =
			  ui::add_button(m_body, "Mark all as read", ui::button_kind::secondary, "notifications-mark-all");
			mark_all->clicked().connect(this, &notifications_view::mark_all_read);
		}

		if(rows.empty() && notices)
		{
			// The notices are the page: no sentence saying it is empty.
			return;
		}
		if(rows.empty())
		{
			// A real sentence, not a bare empty <ul> — a member with nothing
			// to read must be told so, not left staring at silence.
			std::string sentence = m_show_read ? "You have no notifications." : "You have no unread notifications.";
			if(m_before_id != 0)
			{
				sentence = m_show_read ? "There are no older notifications." : "There are no older unread notifications.";
			}
			auto* const empty = m_body->addNew<Wt::WText>();
			empty->setInline(false);
			empty->setHtmlTagName("p");
			empty->setId("notifications-empty");
			ui::set_plain_text(empty, sentence);
			return;
		}

		auto* const list = m_body->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("notification-groups");

		// Once per build, not per row: team_zone() locks and looks the zone up.
		const auto* const zone = attendance::team_zone().value_or(nullptr);
		for(const auto& group: group_by_task(rows))
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("notification-group");
			// A task heads one group per build, so its id is unique here.
			item->setId("notification-group-" + std::to_string(group.task_id));

			// The task's title is the group's heading, and a real link — it
			// works with JS off and is middle-clickable, the same rule
			// board_view's cards follow — and, like theirs, a page link, so it
			// carries no ?wtd= and opens in a new tab.
			auto* const heading = item->addNew<Wt::WContainerWidget>();
			heading->setHtmlTagName("h2");
			heading->setStyleClass("notification-task-heading");
			auto* const link = heading->addNew<Wt::WAnchor>(ui::page_link(task_path(group.task_id)));
			// Format before text: a task title is person-typed.
			ui::set_plain_text(link, group.task_title);
			link->setStyleClass("notification-task-link");

			auto* const row_list = item->addNew<Wt::WContainerWidget>();
			row_list->setHtmlTagName("ul");
			row_list->setStyleClass("notification-rows");
			for(const auto& entry: group.entries)
			{
				const auto phrase = verb_phrase(entry.kind);
				const auto name   = resolve_name(entry.actor_id);

				auto* const row = row_list->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("li");
				row->setId("notification-" + std::to_string(entry.id));
				row->setStyleClass(entry.read ? "notification-row notification-read"
				                              : "notification-row notification-unread");

				// Not colour alone: an unread row has a dot (decoration, so
				// hidden), stronger text (_tasks.scss), and says so in words.
				if(!entry.read)
				{
					auto* const dot = row->addNew<Wt::WText>();
					dot->setStyleClass("notification-dot");
					dot->setAttributeValue("aria-hidden", "true");
				}
				auto* const detail = row->addNew<Wt::WContainerWidget>();
				detail->setHtmlTagName("p");
				detail->setStyleClass("notification-detail");
				if(!entry.read)
				{
					ui::add_text(detail, "Unread: ", "visually-hidden");
				}
				// The name is person-typed: Plain before setText.
				const auto  when     = ui::short_when(entry.occurred_at, m_formats, zone);
				auto* const sentence = detail->addNew<Wt::WText>();
				ui::set_plain_text(sentence, std::format("{} {}. {}", name, phrase, when));

				// Short visible words; a name that starts with them and says
				// which row (WCAG 2.5.3) — its time too, since two comments by
				// one person on one task would otherwise share a name.
				const auto* const verb = entry.read ? "Mark unread" : "Mark read";
				auto* const       button =
				  ui::add_button(row, verb, ui::button_kind::secondary, "notification-mark-" + std::to_string(entry.id));
				button->setAttributeValue(
				  "aria-label", Wt::WString::fromUTF8(std::format("{}: {} {}, {}", verb, name,
				                                                  naming_the_task(phrase, group.task_title), when)));
				button->addStyleClass("notification-mark");
				const long long id   = entry.id;
				const bool      read = !entry.read;
				button->clicked().connect([this, id, read] { mark(id, read); });
				m_row_ids.push_back(id);
			}
		}

		// More below the oldest row loaded: with JavaScript, appended in
		// place; without, the next page, /notifications/before/<id>.
		if(m_floor != 0 && !m_db.notifications_for(m_viewer_id, m_show_read, m_floor, 1).empty())
		{
			const auto floor = m_floor;
			m_body->addNew<ui::scripted_slot>(
			  [this](Wt::WContainerWidget* slot) {
				  auto* const older =
				    ui::add_button(slot, "Show older notifications", ui::button_kind::secondary, "notifications-older");
				  older->addStyleClass("notifications-older");
				  older->clicked().connect(this, &notifications_view::show_older);
			  },
			  [floor](Wt::WContainerWidget* slot) {
				  auto* const older = slot->addNew<Wt::WAnchor>(ui::page_link(notifications_before_path(floor)));
				  older->setId("notifications-older");
				  older->setStyleClass("notifications-older");
				  ui::set_plain_text(older, "Show older notifications");
			  });
		}
	}

	void notifications_view::focus(std::string id)
	{
		// Never setFocus: the pressed control went with the rebuild, and
		// Wt.js would first focus the last element of its own focus history
		// (ui::focus_in_place).
		m_focus_target_id = std::move(id);
		ui::focus_in_place({m_focus_target_id});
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
		// The button went with the rebuild: the heading, and say what happened.
		focus("notifications-heading");
		m_status.announce("All marked read.");
		if(m_on_read)
		{
			m_on_read();
		}
	}

	void notifications_view::mark(long long id, bool read)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		// Where focus may go, in order: this row, the rows after it, then
		// the rows before it, nearest first. Taken before the rebuild.
		std::vector<long long> candidates{id};
		if(const auto at = std::ranges::find(m_row_ids, id); at != m_row_ids.end())
		{
			candidates.insert(candidates.end(), std::next(at), m_row_ids.end());
			for(auto before = at; before != m_row_ids.begin();)
			{
				--before;
				candidates.push_back(*before);
			}
		}

		// False only when the row is not this member's or no longer exists
		// (its task deleted); one already in that state is a quiet no-op.
		const bool theirs =
		  read ? m_db.mark_notification_read(m_viewer_id, id) : m_db.mark_notification_unread(m_viewer_id, id);
		rebuild();

		std::string target = "notifications-heading";
		for(const auto candidate: candidates)
		{
			if(std::ranges::contains(m_row_ids, candidate))
			{
				target = "notification-mark-" + std::to_string(candidate);
				break;
			}
		}
		if(theirs)
		{
			focus(std::move(target));
			m_status.announce(read ? "Marked read." : "Marked unread.");
		}
		else
		{
			// A press that did nothing is a failure: report() shows the
			// summary and focuses it, so no focus_in_place after it
			// (that would move focus off the alert onto the next row).
			m_focus_target_id = "notifications-summary";
			m_status.report("That notification is no longer there.");
		}
		if(m_on_read)
		{
			m_on_read();
		}
	}

	void notifications_view::show_older()
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		const auto page = m_db.notifications_for(m_viewer_id, m_show_read, m_floor, page_size);
		if(page.empty())
		{
			rebuild();
			focus("notifications-heading");
			return;
		}
		m_floor = page.back().id;
		rebuild();
		// The first row the press brought in, where reading carries on.
		focus("notification-mark-" + std::to_string(page.front().id));
	}

	void notifications_view::save_show_read(bool say_saved)
	{
		// ui::actor_check's call-site rule: nothing after a sign-out.
		const auto held = m_check();
		if(!held)
		{
			return;
		}
		m_show_read = m_show_read_box->isChecked();
		// This one preference only: set_prefs writes the whole row.
		m_db.set_show_read_notifications(m_viewer_id, m_show_read);
		// A different list: from the top of this page again.
		m_floor = 0;
		rebuild();
		// The checkbox is outside the rebuild and keeps its focus. Saving as
		// it changes, the box shows the setting itself and nothing is said;
		// the no-JavaScript Save is a press with nothing else to answer it.
		if(say_saved)
		{
			m_status.announce("Saved.");
		}
		else
		{
			// Nothing to say, and an earlier press's words are not about this.
			m_status.clear();
		}
	}
} // namespace tasks
