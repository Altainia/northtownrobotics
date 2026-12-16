#pragma once

#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "tasks/task_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/attendance_notice.hpp"
#include "widgets/document_notice.hpp"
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
	// "Notifications: 3 unread, 1 attendance notice" is its visually-hidden
	// accessible name and its tooltip, and the count (task unread plus
	// attendance notices) is an aria-hidden numeral beside the bell.
	//
	// Contact messages are not the bell's: they are the mail icon beside it
	// (contact::mail_badge), so a new message is counted once, there.
	//
	// The Attendance group (attendance spec §6). attendance_source returns
	// the viewer's forgotten sign-out notices, newest first, or nothing when
	// the viewer is not a student (attendance::bell_notices decides). Asked
	// again on every refresh; injected rather than computed here so
	// src/tasks never depends on src/attendance.
	//
	// The document notice (document highlights spec, "The bell").
	// documents_source returns how many documents highlighted now, with the
	// viewer's own role ticked, reached them since they last opened
	// /documents, or 0 when the session is no longer this member
	// (northtown_app's source re-checks). One row, #notification-documents,
	// a page link to /documents, before the task rows. Every signed-in role
	// has the bell for it; `task_board` (the viewer holds use_task_board,
	// fixed for the widget's life: a capability change rebuilds the member
	// area) decides whether the task half is read at all. Without it the
	// task_db is never called, and "View all notifications" is not drawn,
	// since /notifications is the 404 for such a viewer.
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
	// /notifications must not keep seeing yesterday's count in the
	// header until they hard-reload.
	class notification_badge: public ui::header_panel
	{
	public:
		using attendance_source = std::function<std::vector<attendance_notice>()>;
		using documents_source  = std::function<std::size_t()>;

		// `check` is the sign-in re-check opening the panel runs first: the
		// open sends the list from the server (ui::actor_check's call-site
		// rule; northtown_app passes make_actor_check's).
		notification_badge(task_db& db, long long viewer_id, auth::user_db& users, ui::actor_check check,
		                   attendance_source attendance = {}, documents_source documents = {}, bool task_board = true);
		~notification_badge() override;

		// refresh() and live_refresh() are header_panel's: refresh() (every
		// navigation, and Wt's own on a reload of a live session) collapses the
		// panel WITHOUT moving focus and redraws the count, name and rows from
		// one reload(); live_refresh() (a tick) compares fingerprint() with what
		// was drawn and, only when it moved, reloads and renames the bell,
		// keeping an open panel's rows until its next open. While
		// set_authorized(false) holds, neither loads anything.

		// This widget is bound to one member's id for its whole life.
		// northtown_app::populate_member_area destroys it and builds a new one
		// whenever the signed-in identity changes (sign-in, sign-out), so a
		// second member is never shown through the first member's widget. `authorized` is the caller's answer to
		// "is the CURRENT session still signed in as that same member" —
		// northtown_app is the one that knows both halves of that
		// (session_wants_notification_badge() for the sign-in half, and its
		// own record of which id this widget was built for, for the identity
		// half); this method only acts on the verdict.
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
		task_db&  m_db;
		long long m_viewer_id{0};
		// The last set_authorized verdict (true until one says otherwise).
		// refresh() loads nothing while it is false: Wt calls refresh() on a
		// page reload without asking northtown_app.
		bool              m_authorized{true};
		auth::user_db&    m_users;
		attendance_source m_attendance;
		documents_source  m_documents;
		bool              m_task_board{true};

		// The last load: one already-computed, uncapped, newest-first unread
		// list feeds both halves of the widget, the count (m_entries.size())
		// and the panel's rows (the first five). A single
		// task_db::unread_for(0) call — not unread_count() plus a second
		// unread_for(5) — so the total and the preview can never disagree
		// AND the board is scanned only once per refresh instead of twice.
		// The attendance half comes from one call of its source alongside it. header_panel's count, name_for and fill read only
		// these.
		std::vector<notification_entry> m_entries;
		std::vector<attendance_notice>  m_attendance_notices;
		document_notice                 m_document_notice;

		// The header_panel configuration: callbacks reading `self`'s last load.
		// Static, because it runs in the base initializer, before `self` is
		// constructed: calling a member function then is undefined behavior
		// ([class.base.init]). The callbacks only capture the pointer, and
		// none runs until the constructor body's refresh().
		static ui::header_panel_config config_for(notification_badge* self, ui::actor_check check);

		// Asks every source once and keeps the result; empties it while
		// unauthorized.
		void reload();

		// The tick's cheap read (header_panel_config::fingerprint): the unread
		// rows' task_db::unread_summary (task board holders only), each
		// attendance notice's day and sentence, and the documents count.
		std::string fingerprint();

		// The toggle's count: task unread, attendance notices and documents.
		std::size_t total() const;

		// Renders the panel's rows into the emptied panel: the Attendance group
		// (up to five), the document notice, then the first five task rows,
		// then "View all notifications" (task board holders only).
		void build_panel(Wt::WContainerWidget* panel);
		// build_panel's rows, without the closing "View all notifications".
		void build_rows(Wt::WContainerWidget* panel);
		void build_attendance_group(Wt::WContainerWidget* panel, const std::vector<attendance_notice>& attendance);
		void build_document_row(Wt::WContainerWidget* panel);

		// "a removed member" for an actor id that no longer resolves,
		// matching notifications_view.cpp's own resolve_name and the tasks
		// module's convention generally.
		std::string resolve_name(long long actor_id) const;
	};

	// Whether a session should be handed a notification_badge at all. A free
	// function, not a private predicate buried in northtown_app.cpp, so the
	// exact guard has a name a test can call without standing up a real
	// Wt::WApplication. Since document highlights it is "signed in": every
	// role has the bell (a parent's holds the document notice); the
	// capabilities only decide the badge's `task_board`. northtown_app is
	// still the one that decides whether to CALL it and to construct the
	// widget; this only names the condition.
	bool session_wants_notification_badge(bool signed_in, auth::capability_set capabilities);

	// The bell's accessible name, and its tooltip: "Notifications: 3 unread,
	// 1 attendance notice, 2 documents highlighted since your last visit". A
	// part that is zero is left out; all zero is "No unread notifications".
	// Public so a test can pin every combination without building a widget
	// for each.
	std::string notification_badge_name(std::size_t task_unread, std::size_t attendance = 0,
	                                    std::size_t documents = 0);
} // namespace tasks
