#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WSignal.h>
#include <Wt/WPushButton.h>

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
#include "widgets/outside_press.hpp"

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
	// A <button> disclosure control, same shape as board_view.cpp's move
	// menu: aria-expanded tracks an initially-hidden panel, and Escape closes
	// it and returns focus to the button. board_view's own version of this is
	// written inline in build_card as a pair of lambdas rather than factored
	// into a callable helper, so there is nothing to call into — this class
	// reimplements the identical shape instead of a second, divergent one.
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
	class notification_badge: public Wt::WContainerWidget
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

		// True while the document-level outside-click listener is installed
		// in the browser: exactly while the panel is open. For tests, which
		// cannot see the JavaScript that was queued.
		bool outside_listener_armed() const
		{
			return m_outside.armed();
		}

		// Emitted by the browser when a pointerdown lands outside this
		// widget while the panel is open. Public so a test can stand in for
		// the browser; connected to collapse() (focus stays where the
		// person clicked).
		Wt::JSignal<>& outside_click()
		{
			return m_outside.pressed();
		}

		// Recomputes the unread count and the panel's contents from
		// task_db, and collapses the panel if it was open — WITHOUT moving
		// focus (unlike Escape's close_panel()). See the .cpp's comment on
		// refresh() for why collapsing without stealing focus is the
		// deliberate choice.
		void refresh();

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
		ui::actor_check   m_check;
		contact_source    m_contacts;
		attendance_source m_attendance;

		Wt::WPushButton*      m_toggle{nullptr};
		Wt::WContainerWidget* m_panel{nullptr};

		// One-shot pointerdown listener on the document, installed when the
		// panel opens and removed by collapse() on EVERY close route (toggle,
		// Escape, outside click, refresh(), set_authorized(false)) and by the
		// destructor — populate_member_area destroys and rebuilds this widget,
		// and a listener outliving it must not fire into a dead widget.
		ui::outside_press m_outside{this, "outsideClick", "ntNotifOutside"};

		// Applies one already-computed, uncapped, newest-first unread list to
		// both halves of the widget: the toggle's count (entries.size()) and
		// the panel's rows (the first five). A single task_db::unread_for(0)
		// call feeds both — not unread_count() plus a second unread_for(5) —
		// so the total and the preview can never disagree AND the board is
		// scanned only once per refresh instead of twice. Called from the
		// constructor and again from refresh().
		// The contact half is applied alongside, from one contact_source call.
		void apply_unread(const std::vector<notification_entry>& entries, const contact_notices& contacts,
		                  const std::vector<attendance_notice>& attendance);

		// Asks both sources once and applies the result.
		void reload();

		// Renders the panel's rows: the contact group first (up to five,
		// then "Open the inbox"), then the Attendance group (up to five),
		// then the first five task rows. Clears and repopulates the panel's
		// children exactly the way notifications_view.cpp's own rebuild()
		// does.
		void build_panel(const std::vector<notification_entry>& entries, const contact_notices& contacts,
		                 const std::vector<attendance_notice>& attendance);
		// build_panel's rows, without the closing "View all notifications".
		void build_rows(const std::vector<notification_entry>& entries, const contact_notices& contacts,
		                 const std::vector<attendance_notice>& attendance);
		void build_contact_group(const std::vector<contact_notice>& contacts);
		void build_attendance_group(const std::vector<attendance_notice>& attendance);

		// Hides the panel and sets aria-expanded="false", without touching
		// focus. The shared half of close_panel() (Escape: also moves focus)
		// and refresh() (navigation: must NOT move focus).
		void collapse();

		// The Escape handler: collapse(), then returns focus to m_toggle.
		void close_panel();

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
