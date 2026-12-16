#include "notification_badge.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <cstddef>
#include <utility>

#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/page_link.hpp"
#include "paths.hpp"

namespace tasks
{
	namespace
	{
		// The rows of each kind the panel previews; the rest are one click
		// away on the full list.
		constexpr std::size_t panel_cap = 5;
	} // namespace

	// The count spelled out as words, never a bare numeral or a styled dot
	// on its own: a numeral alone says nothing to a screen reader. The
	// zero-count wording borrows notifications_view's "You have no unread
	// notifications." rather than inventing a second phrase for the same
	// fact.
	std::string notification_badge_name(std::size_t task_unread, std::size_t attendance, std::size_t documents)
	{
		if(task_unread == 0 && attendance == 0 && documents == 0)
		{
			return "No unread notifications";
		}
		std::string name  = "Notifications: ";
		bool        first = true;
		const auto  part  = [&name, &first](std::size_t n, const char* one, const char* many) {
      if(n == 0)
      {
        return;
      }
      name += (first ? "" : ", ") + std::to_string(n) + (n == 1 ? one : many);
      first = false;
		};
		part(task_unread, " unread", " unread");
		part(attendance, " attendance notice", " attendance notices");
		part(documents, " document highlighted since your last visit", " documents highlighted since your last visit");
		return name;
	}

	notification_badge::notification_badge(task_db& db, long long viewer_id, auth::user_db& users,
	                                       ui::actor_check check, attendance_source attendance,
	                                       documents_source documents, bool task_board):
	  ui::header_panel{config_for(this, std::move(check))},
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_attendance{std::move(attendance)},
	  m_documents{std::move(documents)},
	  m_task_board{task_board}
	{
		// header_panel asks nothing in its constructor, so the first draw is
		// here, once the sources above are in place.
		refresh();
	}

	notification_badge::~notification_badge() = default;

	ui::header_panel_config notification_badge::config_for(notification_badge* self, ui::actor_check check)
	{
		// Called before `self` is constructed (see the header): the callbacks
		// only capture the pointer, and header_panel calls none of them until
		// the constructor body's refresh().
		return ui::header_panel_config{
		  .id_prefix   = "notification",
		  .glyph       = ui::icon::bell,
		  .outside_key = "ntNotifOutside",
		  // The spoken name says which part is which; the numeral is the
		  // parts added, one thing to look at.
		  .name_for =
		    [self](std::size_t) {
			    return notification_badge_name(self->m_entries.size(), self->m_attendance_notices.size(),
			                                   self->m_document_notice.count);
		    },
		  .fill        = [self](Wt::WContainerWidget* panel) { self->build_panel(panel); },
		  .count       = [self] { return self->total(); },
		  .check       = std::move(check),
		  .fingerprint = [self] { return self->fingerprint(); },
		  .load        = [self] { self->reload(); },
		};
	}

	std::size_t notification_badge::total() const
	{
		// m_entries.size(), not a separate unread_count() call: unread_for(0)
		// IS the uncapped total, the same number task_db::unread_count would
		// recompute from scratch.
		return m_entries.size() + m_attendance_notices.size() + m_document_notice.count;
	}

	std::string notification_badge::fingerprint()
	{
		// Read on every tick (header_panel::live_refresh), so only counters:
		// the unread rows' aggregate, never the rows. A blanked badge says
		// one constant and so loads nothing; refresh() then draws only the
		// empty state set_authorized left.
		if(!m_authorized)
		{
			return "blank";
		}
		std::string out;
		if(m_task_board)
		{
			const auto unread = m_db.unread_summary(m_viewer_id);
			out += "t" + std::to_string(unread.count) + ":" + std::to_string(unread.newest_id) + ":" +
			       std::to_string(unread.id_sum);
		}
		// Each notice's day and sentence: the sentence follows the reader's
		// Dates and times, which another tab may have saved.
		if(m_attendance)
		{
			for(const auto& notice: m_attendance())
			{
				out += "|a" + notice.date_iso + ":" + notice.sentence;
			}
		}
		out += "|d" + std::to_string(m_documents ? m_documents() : 0);
		return out;
	}

	void notification_badge::reload()
	{
		// Wt calls refresh() itself on a reload of a live session and on
		// setLocale, without asking northtown_app: a badge
		// set_authorized(false) blanked stays blank, loading nothing.
		if(!m_authorized)
		{
			m_entries.clear();
			m_attendance_notices.clear();
			m_document_notice = {};
			return;
		}
		// The attendance and documents sources are asked every time, never
		// cached: each re-checks whether this session is still this member
		// (and, for attendance, a student's). Without the task board the
		// task_db is never asked: such a viewer has no task notifications.
		m_entries            = m_task_board ? m_db.unread_for(m_viewer_id, 0) : std::vector<notification_entry>{};
		m_attendance_notices = m_attendance ? m_attendance() : std::vector<attendance_notice>{};
		m_document_notice    = document_notice{.count = m_documents ? m_documents() : 0};
	}

	void notification_badge::set_authorized(bool authorized)
	{
		m_authorized = authorized;
		if(!authorized)
		{
			// Blank first, then hide -- see the header comment on why both:
			// hide() alone would leave the previous member's task titles
			// sitting in the DOM, readable by anyone who inspects it or by
			// any later CSS override, until this widget happens to
			// rebuild. Emptying the last load drives it back to the exact
			// zero-unread state the empty-panel branch already renders for
			// a member with nothing unread, so there is nothing new to
			// reason about on the render side. reload() empties it while
			// m_authorized is false.
			ui::header_panel::refresh();
			hide();
			return;
		}
		show();
		refresh();
	}

	std::string notification_badge::resolve_name(long long actor_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, actor_id);
	}

	void notification_badge::build_attendance_group(Wt::WContainerWidget*                 panel,
	                                                const std::vector<attendance_notice>& attendance)
	{
		// A labelled group, not a heading: the panel sits in the site header,
		// before the page's own <h1>, and a heading here would start every
		// page's outline with the bell.
		auto* const group = panel->addNew<Wt::WContainerWidget>();
		group->setStyleClass("notification-attendance-group");
		group->setAttributeValue("role", "group");
		group->setAttributeValue("aria-labelledby", "notification-attendance-heading");

		auto* const heading = ui::add_block(group, "Attendance", "notification-group-heading");
		heading->setId("notification-attendance-heading");

		auto* const list = group->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		const auto shown = std::min(panel_cap, attendance.size());
		for(std::size_t i = 0; i < shown; ++i)
		{
			const auto& notice = attendance[i];

			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("notification-attendance-row");

			// A plain URL, not an internal path: the fragment is the day's
			// anchor on the record, which a Wt internal path cannot carry.
			// The record marks the day seen when it is drawn.
			auto* const link = item->addNew<Wt::WAnchor>(Wt::WLink(Wt::LinkType::Url, notice.href));
			link->setId("notification-attendance-" + notice.date_iso);
			link->setStyleClass("notification-attendance-link");
			// The whole sentence, wrapped rather than cut short: it is the
			// notice, and the date is in it.
			ui::set_plain_text(link, notice.sentence);
		}
	}

	void notification_badge::build_document_row(Wt::WContainerWidget* panel)
	{
		// One row however many: it clears only by opening /documents, which
		// marks the visit, so there is no per-document link or "mark read".
		auto* const row = panel->addNew<Wt::WContainerWidget>();
		row->setStyleClass("notification-documents-row");
		auto* const link = row->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::documents_path}));
		link->setId("notification-documents");
		link->setStyleClass("notification-documents-link");
		ui::set_plain_text(link, document_notice_sentence(m_document_notice.count));
	}

	void notification_badge::build_panel(Wt::WContainerWidget* panel)
	{
		build_rows(panel);

		// Only for a task board holder: for anyone else /notifications is the
		// ordinary 404, so the link would lead nowhere.
		if(!m_task_board)
		{
			return;
		}

		// Always last, whatever the panel holds: the full list is a page of
		// its own, and the panel is only its newest few.
		auto* const all = panel->addNew<Wt::WAnchor>(ui::page_link(std::string{notifications_root}));
		all->setId("notifications-view-all");
		all->setStyleClass("notifications-view-all");
		ui::set_plain_text(all, "View all notifications");
	}

	void notification_badge::build_rows(Wt::WContainerWidget* panel)
	{
		const auto& all_entries = m_entries;
		const auto& attendance  = m_attendance_notices;
		if(!attendance.empty())
		{
			build_attendance_group(panel, attendance);
		}
		if(m_document_notice.count > 0)
		{
			build_document_row(panel);
		}

		// Newest first, capped at five here (rather than in the query): the
		// panel is a preview, not the full /notifications page,
		// which is one click away from every row below. all_entries is
		// already the uncapped, newest-first list total() also counted
		// from, so capping is a plain slice rather than a second query.
		const std::vector<notification_entry> entries{
		  all_entries.begin(),
		  all_entries.begin() + static_cast<std::ptrdiff_t>(std::min(panel_cap, all_entries.size()))};

		if(entries.empty())
		{
			// Only when every part is empty: a panel holding attendance rows
			// or the document notice and no task rows is not "no unread
			// notifications".
			if(!attendance.empty() || m_document_notice.count > 0)
			{
				return;
			}
			auto* const empty = panel->addNew<Wt::WText>();
			empty->setInline(false);
			// Plain before setText: WText defaults to XHTML. Fixed English
			// text here, but the same ordering discipline applies uniformly
			// rather than only where it happens to matter today.
			ui::set_plain_text(empty, "You have no unread notifications.");
			return;
		}

		auto* const list = panel->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& entry: entries)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			// A real link, not a click-handler <div> — it works with JS off
			// and it is middle-clickable, the same rule board_view.cpp's
			// cards and notifications_view.cpp's own rows follow.
			auto* const link = item->addNew<Wt::WAnchor>(ui::page_link("/tasks/" + std::to_string(entry.task_id)));
			// Format before text: a task title is person-typed. WAnchor's
			// default TextFormat is XHTML, which would let a title
			// containing markup render as that markup instead of literal
			// text — this ordering has shipped wrong four times on this
			// branch already (form_field.hpp's own comment records it).
			ui::set_plain_text(link, entry.task_title);

			auto* const detail = item->addNew<Wt::WText>();
			detail->setInline(false);
			// resolve_name returns a person-typed display name (or the
			// fixed "a removed member" fallback) — Plain before setText,
			// the same ordering as the anchor above.
			ui::set_plain_text(detail, resolve_name(entry.actor_id));
		}
	}

	bool session_wants_notification_badge(bool signed_in, auth::capability_set /*capabilities*/)
	{
		// Every signed-in role: the capabilities decide only the badge's
		// task_board (see the header).
		return signed_in;
	}
} // namespace tasks
