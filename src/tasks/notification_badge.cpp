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
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_users{users},
	  m_formats{formats},
	  m_check{std::move(check)},
	  m_contacts{std::move(contacts)},
	  m_attendance{std::move(attendance)}
	{
		setStyleClass("notification-badge");

		// A bell, through the icon system rather than a hand-placed <svg>: the
		// sentence below is its visually-hidden name and its tooltip, and the
		// unread count, when there is one, is an aria-hidden numeral beside
		// the bell. apply_unread() rebuilds all three together.
		m_toggle = ui::add_icon_button(this, ui::icon::bell, notification_badge_name(0, 0));
		m_toggle->setId("notification-toggle");
		m_toggle->setAttributeValue("aria-expanded", "false");

		m_panel = addNew<Wt::WContainerWidget>();
		m_panel->setId("notification-panel");
		m_panel->setStyleClass("notification-panel");
		m_panel->hide();

		// One uncapped, newest-first pass feeds both the toggle's count and
		// the panel's rows — see apply_unread's header comment for why this
		// replaced a separate unread_count() plus unread_for(id, 5).
		reload();

		m_toggle->clicked().connect([this] {
			const bool opening = m_panel->isHidden();
			if(opening)
			{
				// Opening sends the list from the server (a hidden panel's
				// content is sent when it is shown), so the sign-in first
				// (ui::actor_check's call-site rule). Signed out, the tab is
				// already on /members, and this badge was retired with the
				// member area it sat in: nothing after the return.
				const auto held = m_check();
				if(!held)
				{
					return;
				}
				m_panel->show();
				m_toggle->setAttributeValue("aria-expanded", "true");
				m_outside.arm(*this);
			}
			else
			{
				collapse();
			}
		});

		// A click outside closes the panel WITHOUT moving focus: the person
		// clicked somewhere else on purpose and focus belongs there.
		m_outside.pressed().connect([this] { collapse(); });

		// Escape closes the panel and returns focus to the toggle button
		// that opened it. Bound on `this` — the container that is the
		// common ancestor of both m_toggle and m_panel — matching
		// board_view.cpp's build_card exactly: right after the click that
		// opens the panel, focus is still on the toggle itself (a sibling of
		// m_panel, not a descendant), so a listener on m_panel alone would
		// miss that keypress. Guarded on the panel actually being open so
		// this does nothing while it is closed.
		keyWentDown().connect([this](const Wt::WKeyEvent& event) {
			if(event.key() == Wt::Key::Escape && !m_panel->isHidden())
			{
				close_panel();
			}
		});
	}

	// The outside-press listener is removed by m_outside's own destructor:
	// populate_member_area destroys and rebuilds this widget, and a listener
	// outliving it must not fire into a dead widget.
	notification_badge::~notification_badge() = default;

	void notification_badge::collapse()
	{
		m_outside.disarm();
		m_panel->hide();
		m_toggle->setAttributeValue("aria-expanded", "false");
	}

	void notification_badge::close_panel()
	{
		collapse();
		m_toggle->setFocus(true);
	}

	void notification_badge::refresh()
	{
		// Collapses the panel rather than rebuilding it open — via collapse(),
		// NOT close_panel(): close_panel()'s setFocus(true) is right for
		// Escape, where the member's focus is known to be on the panel they
		// are dismissing, but wrong here. handle_path calls refresh() on
		// EVERY internal path change, including plain navigation to an
		// unrelated page that never touched this badge at all, and yanking
		// focus onto the toggle button on every such navigation would be a
		// worse bug than the staleness this method fixes. Rebuilding the
		// panel in place while it stayed open would carry its own focus
		// hazard anyway: build_panel() below clears and repopulates the
		// panel's own children, so a row the member had focused inside it
		// would be destroyed out from under them mid-navigation. Collapsing
		// first keeps aria-expanded and the hidden panel consistent with
		// each other without touching focus at all.
		collapse();

		// One uncapped, newest-first pass feeds both halves — see
		// apply_unread's header comment.
		reload();
	}

	void notification_badge::reload()
	{
		// The contact source is asked every time, never cached: it is the
		// one that re-checks whether this session may still read the inbox.
		apply_unread(m_db.unread_for(m_viewer_id, 0),
		             m_contacts ? m_contacts() : contact_notices{},
		             m_attendance ? m_attendance() : std::vector<attendance_notice>{});
	}

	void notification_badge::set_authorized(bool authorized)
	{
		if(!authorized)
		{
			// Blank first, then hide -- see the header comment on why both:
			// hide() alone would leave the previous member's task titles
			// sitting in the DOM, readable by anyone who inspects it or by
			// any later CSS override, until this widget happens to
			// rebuild. apply_unread({}) drives it back to the exact
			// zero-unread state the empty-panel branch already renders for
			// a member with nothing unread, so there is nothing new to
			// reason about on the render side.
			collapse();
			apply_unread({}, {}, {});
			hide();
			return;
		}
		show();
		refresh();
	}

	void notification_badge::apply_unread(const std::vector<notification_entry>& entries,
	                                      const contact_notices&                  contacts,
	                                      const std::vector<attendance_notice>&   attendance)
	{
		// entries.size(), not a separate unread_count() call: unread_for(0)
		// IS the uncapped total, so counting the vector this loop already
		// has in hand is the same number task_db::unread_count would
		// recompute from scratch — without recomputing it. The panel below
		// takes its first five from this same list, so the toggle and the
		// panel are reading the identical query result rather than two
		// independent ones that happen to agree.
		//
		// The numeral is only drawn for a non-zero count: a "0" beside the
		// bell would read as something to look at when there is nothing.
		//
		// The numeral is the two halves added: one thing to look at, and the
		// spoken name says which is which. The contact half is the source's
		// uncapped total, never the number of rows it handed over.
		const auto unread = entries.size();
		const auto total  = unread + contacts.total + attendance.size();
		ui::set_icon_button(m_toggle,
		                    ui::icon::bell,
		                    notification_badge_name(unread, contacts.total, attendance.size()),
		                    total == 0 ? std::string{} : std::to_string(total));

		m_panel->clear();
		build_panel(entries, contacts, attendance);
	}

	std::string notification_badge::resolve_name(long long actor_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, actor_id);
	}

	void notification_badge::build_contact_group(const std::vector<contact_notice>& contacts)
	{
		const auto* const zone = attendance::team_zone().value_or(nullptr);
		// A labelled group rather than a heading: the panel sits in the site
		// header, before the page's own <h1>, and a heading here would start
		// every page's outline with the bell.
		auto* const group = m_panel->addNew<Wt::WContainerWidget>();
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

	void notification_badge::build_attendance_group(const std::vector<attendance_notice>& attendance)
	{
		// The contact group's shape: a labelled group, not a heading (the
		// panel sits before the page's <h1>).
		auto* const group = m_panel->addNew<Wt::WContainerWidget>();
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

	void notification_badge::build_panel(const std::vector<notification_entry>& entries,
	                                     const contact_notices&                  contacts,
	                                     const std::vector<attendance_notice>&   attendance)
	{
		build_rows(entries, contacts, attendance);

		// Always last, whatever the panel holds: the full list is a page of
		// its own, and the panel is only its newest few.
		auto* const all = m_panel->addNew<Wt::WAnchor>(ui::page_link(std::string{notifications_root}));
		all->setId("notifications-view-all");
		all->setStyleClass("notifications-view-all");
		ui::set_plain_text(all, "View all notifications");
	}

	void notification_badge::build_rows(const std::vector<notification_entry>& all_entries,
	                                     const contact_notices&                  contacts,
	                                     const std::vector<attendance_notice>&   attendance)
	{
		if(!contacts.newest.empty())
		{
			build_contact_group(contacts.newest);
		}
		if(!attendance.empty())
		{
			build_attendance_group(attendance);
		}

		// Newest first, capped at five here (rather than in the query): the
		// panel is a preview, not the full /tasks/notifications screen,
		// which is one click away from every row below. all_entries is
		// already the uncapped, newest-first list apply_unread also counted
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
			auto* const empty = m_panel->addNew<Wt::WText>();
			empty->setInline(false);
			// Plain before setText: WText defaults to XHTML. Fixed English
			// text here, but the same ordering discipline applies uniformly
			// rather than only where it happens to matter today.
			ui::set_plain_text(empty, "You have no unread notifications.");
			return;
		}

		auto* const list = m_panel->addNew<Wt::WContainerWidget>();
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
