#pragma once

#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/attendance_notice.hpp"
#include "widgets/contact_notice.hpp"
#include "widgets/header_panel.hpp"

namespace tasks
{
	// The unread-notifications control in the site header — the one Part B
	// surface that appears outside /tasks. It lives in site_shell's member
	// area (site_shell::member_area(), the header's <nav aria-label="Member">),
	// which site_shell keeps empty and opaque: the shell renders every page on
	// this site, including public ones, and giving it a session and a task_db
	// would put a tasks query on the home page and the contact form.
	// northtown_app::populate_member_area knows the session and decides
	// whether to build one at all (see session_wants_notification_badge
	// below), at construction, at sign-in and at sign-out alike.
	//
	// The toggle is a bell icon button (ui::add_icon_button): the sentence
	// "Notifications: 3 unread, 1 new contact message" is its visually-hidden
	// accessible name and its tooltip, and the count (task unread plus contact
	// new) is an aria-hidden numeral beside the bell.
	//
	// The contact group. contact_source returns the viewer's uncapped count
	// of new contact messages and the newest few of them, or nothing when the
	// session may not read the inbox; it is asked again on every refresh, so a lost administer_site
	// drops the group at the next navigation. Injected rather than taken as a
	// contact_db so src/tasks never depends on src/contact. An empty function
	// means no contact group, ever.
	//
	// The Attendance group (attendance spec §6). attendance_source returns
	// the viewer's forgotten sign-out notices, newest first, or nothing when
	// the viewer is not a student (attendance::bell_notices decides). Asked
	// again on every refresh, like the contact source; injected for the
	// same reason, so src/tasks never depends on src/attendance. A
	// separate group type, not a reuse of the contact group's, because the
	// rows are different things: a sentence and a link to a day.
	//
	// The button, the panel under it, the closes (the button, an outside
	// press, Escape) and where focus goes, the count beside the bell and the
	// re-check at a press are ui::header_panel's (prefix "notification", so
	// #notification-toggle and #notification-panel). This class is the bell's
	// own half: what it loads, its name, and its rows.
	//
	// auth::user_db& is taken and stored by REFERENCE, never through
	// render_context — render_context is a stack local that dies when the
	// render returns, and capturing it into a widget member caused a
	// use-after-return Critical earlier in this project. northtown_app hands
	// this its own long-lived m_users, exactly as tasks_shell.cpp does for
	// notifications_view and comment_thread.
	//
	// northtown_app calls refresh() once per internal path change (from
	// handle_path, which already runs on every one) — this widget is built
	// once per browser session but that session persists across many page
	// views, and a member who marks their notifications read on
	// /tasks/notifications must not keep seeing yesterday's count in the
	// header until they hard-reload.
	class notification_badge: public ui::header_panel
	{
	public:
		using contact_source    = std::function<contact_notices()>;
		using attendance_source = std::function<std::vector<attendance_notice>()>;

		// `check` is the sign-in re-check opening the panel runs first: the
		// open sends the list from the server (ui::actor_check's call-site
		// rule; northtown_app passes make_actor_check's).
		notification_badge(task_db&          db,
		                   long long         viewer_id,
		                   auth::user_db&    users,
		                   const display::date_format& formats,
		                   ui::actor_check   check,
		                   contact_source    contacts   = {},
		                   attendance_source attendance = {});
		~notification_badge() override;

		// Reloads the unread list and both groups, then header_panel::refresh():
		// the panel collapses WITHOUT moving focus (unlike Escape's close()),
		// and the count, name and rows are redrawn from that one load.
		// Overrides header_panel::refresh(), itself an override of
		// Wt::WWidget::refresh(), which Wt calls on a reload of a live
		// session and on setLocale. outside_listener_armed() and
		// outside_click() are header_panel's.
		void refresh() override;

		// This widget is bound to one member's id for its whole life.
		// northtown_app::populate_member_area destroys it and builds a new one
		// whenever the signed-in identity changes (sign-in, sign-out), so a
		// second member is never shown through the first member's widget. `authorized` is the caller's answer to
		// "does the CURRENT session still belong to that same member and
		// still hold use_task_board" — northtown_app is the one that knows
		// both halves of that (session_wants_notification_badge() for the
		// capability half, and its own record of which id this widget was
		// built for, for the identity half); this method only acts on the
		// verdict.
		//
		// false hides the widget AND blanks its content (collapses the
		// panel and clears both halves back to the zero-unread state) —
		// not hide() alone. A shared machine is the reason: sign-out used
		// to leave this widget exactly as it was — the count still
		// showing, the panel still openable and still naming the previous
		// member's watched task titles — for whoever sat down at the
		// browser next. Hiding removes it from view; blanking means even a
		// DOM inspection or a later CSS override finds nothing left to
		// read.
		//
		// true re-shows it and calls refresh(). northtown_app still passes
		// false whenever the session's id is not the one this widget was
		// built for — a second line behind populate_member_area's rebuild,
		// so a path that ever changes identity without rebuilding shows
		// nothing rather than the wrong member's data.
		void set_authorized(bool authorized);

	private:
		task_db&       m_db;
		long long      m_viewer_id{0};
		auth::user_db& m_users;
		// northtown_app's m_formats, which it recomputes in place on a
		// Dates and times save, so a refresh() shows the new choice.
		const display::date_format& m_formats;
		contact_source    m_contacts;
		attendance_source m_attendance;

		// The last load: one already-computed, uncapped, newest-first unread
		// list feeds both halves of the widget, the count (m_entries.size())
		// and the panel's rows (the first five). A single
		// task_db::unread_for(0) call — not unread_count() plus a second
		// unread_for(5) — so the total and the preview can never disagree
		// AND the board is scanned only once per refresh instead of twice.
		// The contact and attendance halves come from one call of each source
		// alongside it. header_panel's count, name_for and fill read only
		// these.
		std::vector<notification_entry> m_entries;
		contact_notices                 m_contact_notices;
		std::vector<attendance_notice>  m_attendance_notices;

		// The header_panel configuration: callbacks reading `self`'s last load.
		// Static, because it runs in the base initializer, before `self` is
		// constructed: calling a member function then is undefined behavior
		// ([class.base.init]). The callbacks only capture the pointer, and
		// none runs until the constructor body's refresh().
		static ui::header_panel_config config_for(notification_badge* self, ui::actor_check check);

		// Asks every source once and keeps the result.
		void reload();

		// The toggle's count: task unread plus contact new (the source's
		// uncapped total, never the rows it handed over) plus attendance.
		std::size_t total() const;

		// Renders the panel's rows into the emptied panel: the contact group
		// first (up to five, then "Open the inbox"), then the Attendance group
		// (up to five), then the first five task rows, then "View all
		// notifications".
		void build_panel(Wt::WContainerWidget* panel);
		// build_panel's rows, without the closing "View all notifications".
		void build_rows(Wt::WContainerWidget* panel);
		void build_contact_group(Wt::WContainerWidget* panel, const std::vector<contact_notice>& contacts);
		void build_attendance_group(Wt::WContainerWidget* panel, const std::vector<attendance_notice>& attendance);

		// "a removed member" for an actor id that no longer resolves,
		// matching notifications_view.cpp's own resolve_name and the tasks
		// module's convention generally.
		std::string resolve_name(long long actor_id) const;
	};

	// Whether a session should be handed a notification_badge at all. A free
	// function, not a private predicate buried in northtown_app.cpp, so the
	// exact guard — signed in AND holding use_task_board — has a name a test
	// can call without standing up a real Wt::WApplication. northtown_app is
	// still the one that decides whether to CALL it and to construct the
	// widget; this only names the condition.
	bool session_wants_notification_badge(bool signed_in, auth::capability_set capabilities);

	// The bell's accessible name, and its tooltip: "Notifications: 3 unread,
	// 1 new contact message, 1 attendance notice". A part that is zero is
	// left out; all zero is "No unread notifications". Public so a test can
	// pin every combination without building a widget for each.
	std::string notification_badge_name(std::size_t task_unread, std::size_t contact_new,
	                                    std::size_t attendance = 0);
} // namespace tasks
