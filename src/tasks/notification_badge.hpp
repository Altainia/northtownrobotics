#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>

#include <string>

#include "auth/capability.hpp"
#include "auth/user_db.hpp"
#include "tasks/task_db.hpp"

namespace tasks
{
	// The unread-notifications control in the site header — the one Part B
	// surface that appears outside /tasks. site_shell takes it as an opaque
	// Wt::WWidget (see site_shell.hpp's header_extra parameter): the shell
	// renders every page on this site, including public ones, and giving it a
	// session and a task_db would put a tasks query on the home page and the
	// contact form. northtown_app knows the session and decides whether to
	// build one at all (see session_wants_notification_badge below); this
	// class only finds a place for it once built.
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
	class notification_badge: public Wt::WContainerWidget
	{
	public:
		notification_badge(task_db& db, long long viewer_id, auth::user_db& users);

	private:
		task_db&       m_db;
		long long      m_viewer_id{0};
		auth::user_db& m_users;

		Wt::WPushButton*      m_toggle{nullptr};
		Wt::WContainerWidget* m_panel{nullptr};

		// Newest-first, capped at five: task_db::unread_for(viewer, 5). Built
		// once at construction — this widget's whole lifetime is one render,
		// like every other tasks screen.
		void build_panel();

		// The Escape handler: hides the panel, sets aria-expanded="false",
		// and returns focus to m_toggle.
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
} // namespace tasks
