#include "notification_badge.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <cstddef>
#include <utility>

#include "attendance/team_clock.hpp"
#include "widgets/date_text.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/page_link.hpp"

namespace tasks
{
	namespace
	{
		// The contact rows the panel previews; the rest are one click away
		// on /admin/inbox, the same cap the task rows use.
		constexpr std::size_t panel_cap = 5;
	} // namespace

	// The count spelled out as words, never a bare numeral or a styled dot
	// on its own: a numeral alone says nothing to a screen reader. The
	// zero-count wording borrows notifications_view's "You have no unread
	// notifications." rather than inventing a second phrase for the same
	// fact.
	std::string notification_badge_name(std::size_t task_unread, std::size_t contact_new, std::size_t attendance)
	{
		if(task_unread == 0 && contact_new == 0 && attendance == 0)
		{
			return "No unread notifications";
		}
		std::string name = "Notifications: ";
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
		part(contact_new, " new contact message", " new contact messages");
		part(attendance, " attendance notice", " attendance notices");
		return name;
	}

	notification_badge::notification_badge(task_db&          db,
	                                       long long         viewer_id,
	                                       auth::user_db&    users,
	                                       const display::date_format& formats,
	                                       ui::actor_check   check,
	                                       contact_source    contacts,
	                                       attendance_source attendance):
	  ui::header_panel{config_for(this, std::move(check))},
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_formats{formats},
	  m_contacts{std::move(contacts)},
	  m_attendance{std::move(attendance)}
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
		  .name_for = [self](std::size_t) {
			  return notification_badge_name(self->m_entries.size(), self->m_contact_notices.total,
			                                 self->m_attendance_notices.size());
		  },
		  .fill  = [self](Wt::WContainerWidget* panel) { self->build_panel(panel); },
		  .count = [self] { return self->total(); },
		  .check = std::move(check),
		};
	}

	std::size_t notification_badge::total() const
	{
		// m_entries.size(), not a separate unread_count() call: unread_for(0)
		// IS the uncapped total, the same number task_db::unread_count would
		// recompute from scratch.
		return m_entries.size() + m_contact_notices.total + m_attendance_notices.size();
	}

	void notification_badge::refresh()
	{
		// header_panel::refresh() collapses the panel rather than leaving it
		// open, WITHOUT close()'s focus: close()'s setFocus(true) is right for
		// Escape, where the member's focus is known to be on the panel they
		// are dismissing, but wrong here. handle_path calls refresh() on
		// EVERY internal path change, including plain navigation to an
		// unrelated page that never touched this badge at all, and yanking
		// focus onto the toggle button on every such navigation would be a
		// worse bug than the staleness this method fixes. Rebuilding the
		// panel in place while it stayed open would carry its own focus
		// hazard anyway: the redraw clears and repopulates the panel's own
		// children, so a row the member had focused inside it would be
		// destroyed out from under them mid-navigation.
		reload();
		ui::header_panel::refresh();
	}

	void notification_badge::reload()
	{
		// The contact source is asked every time, never cached: it is the
		// one that re-checks whether this session may still read the inbox.
		m_entries            = m_db.unread_for(m_viewer_id, 0);
		m_contact_notices    = m_contacts ? m_contacts() : contact_notices{};
		m_attendance_notices = m_attendance ? m_attendance() : std::vector<attendance_notice>{};
	}

	void notification_badge::set_authorized(bool authorized)
	{
		if(!authorized)
		{
			// Blank first, then hide -- see the header comment on why both:
			// hide() alone would leave the previous member's task titles
			// sitting in the DOM, readable by anyone who inspects it or by
			// any later CSS override, until this widget happens to
			// rebuild. Emptying the last load drives it back to the exact
			// zero-unread state the empty-panel branch already renders for
			// a member with nothing unread, so there is nothing new to
			// reason about on the render side.
			m_entries.clear();
			m_contact_notices    = contact_notices{};
			m_attendance_notices.clear();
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

	void notification_badge::build_contact_group(Wt::WContainerWidget* panel, const std::vector<contact_notice>& contacts)
	{
		const auto* const zone = attendance::team_zone().value_or(nullptr);
		// A labelled group rather than a heading: the panel sits in the site
		// header, before the page's own <h1>, and a heading here would start
		// every page's outline with the bell.
		auto* const group = panel->addNew<Wt::WContainerWidget>();
		group->setStyleClass("notification-contact-group");
		group->setAttributeValue("role", "group");
		group->setAttributeValue("aria-labelledby", "notification-contact-heading");

		auto* const heading = ui::add_block(group, "Contact messages", "notification-group-heading");
		heading->setId("notification-contact-heading");

		auto* const list = group->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		const auto shown = std::min(panel_cap, contacts.size());
		for(std::size_t i = 0; i < shown; ++i)
		{
			const auto& notice = contacts[i];

			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("notification-contact-row");

			// One line however long the subject (_tasks.scss): the link
			// shrinks and ends in an ellipsis, the time beside it never does.
			// The whole subject stays in the DOM for a screen reader, and no
			// title attribute — the message itself is one click away.
			auto* const link = item->addNew<Wt::WAnchor>(
			  ui::page_link("/admin/inbox/" + std::to_string(notice.id)));
			link->setStyleClass("notification-contact-subject");
			// A subject is typed by a stranger on the public form: Plain
			// before setText, through the helper.
			ui::set_plain_text(link, notice.subject.empty() ? std::string{"(no subject)"} : notice.subject);

			auto* const when = ui::add_text(item,
			                                ui::short_when(notice.received_at, m_formats,
			                                               zone),
			                                "notification-contact-time");
			when->setHtmlTagName("time");
			// received_at is UTC, so the machine-readable form says so.
			when->setAttributeValue("datetime", notice.received_at.toString("yyyy-MM-ddTHH:mm:ss").toUTF8() + "Z");
		}

		auto* const open = group->addNew<Wt::WAnchor>(ui::page_link("/admin/inbox"));
		open->setId("notification-open-inbox");
		open->setStyleClass("notification-open-inbox");
		ui::set_plain_text(open, "Open the inbox");
	}

	void notification_badge::build_attendance_group(Wt::WContainerWidget*                 panel,
	                                                const std::vector<attendance_notice>& attendance)
	{
		// The contact group's shape: a labelled group, not a heading (the
		// panel sits before the page's <h1>).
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

	void notification_badge::build_panel(Wt::WContainerWidget* panel)
	{
		build_rows(panel);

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
		const auto& contacts    = m_contact_notices;
		const auto& attendance  = m_attendance_notices;
		if(!contacts.newest.empty())
		{
			build_contact_group(panel, contacts.newest);
		}
		if(!attendance.empty())
		{
			build_attendance_group(panel, attendance);
		}

		// Newest first, capped at five here (rather than in the query): the
		// panel is a preview, not the full /tasks/notifications screen,
		// which is one click away from every row below. all_entries is
		// already the uncapped, newest-first list total() also counted
		// from, so capping is a plain slice rather than a second query.
		const std::vector<notification_entry> entries{
		  all_entries.begin(), all_entries.begin() + static_cast<std::ptrdiff_t>(std::min(panel_cap, all_entries.size()))};

		if(entries.empty())
		{
			// Only when every part is empty: a panel holding contact or
			// attendance rows and no task rows is not "no unread
			// notifications".
			if(!contacts.newest.empty() || !attendance.empty())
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
			auto* const link = item->addNew<Wt::WAnchor>(
			  ui::page_link("/tasks/" + std::to_string(entry.task_id)));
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

	bool session_wants_notification_badge(bool signed_in, auth::capability_set capabilities)
	{
		return signed_in && auth::can(capabilities, auth::capability::use_task_board);
	}
} // namespace tasks
