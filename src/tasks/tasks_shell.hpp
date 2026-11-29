#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <memory>
#include <string>

#include "tasks/tasks_routes.hpp"
#include "widgets/render_context.hpp"

namespace tasks
{
	// The frame every tasks screen renders inside: the page's single <h1>,
	// the sub-navigation, and an empty body the screen fills.
	//
	// The frame owns the <h1> for the reason admin_shell does: one <h1> per
	// page is a site-wide rule and an axe rule, and the failure when a screen
	// forgets it is invisible to whoever is editing that screen.
	class tasks_shell: public Wt::WContainerWidget
	{
	public:
		// unread_notifications feeds only the Notifications sub-nav link's
		// own text ("Notifications (3 unread)") — real text, never a bare
		// numeral or a styled dot, so a screen reader announces something.
		// Callers that do not care what it says for other screens still
		// have to pass the real count, because this constructor builds the
		// WHOLE sub-nav, including that link, every time.
		tasks_shell(screen active, const std::string& title, bool can_manage, std::size_t unread_notifications);

		Wt::WContainerWidget* body() { return m_body; }
		// Beside the heading, opposite it: the board's "+ New task". Null for
		// a screen that draws its own heading (an empty title).
		Wt::WContainerWidget* heading_actions() { return m_heading_actions; }

		// Rewrites the Notifications link's text, which is its accessible
		// name, and the data-label copy of it. The count is baked in at
		// construction, so a screen that marks notifications read (the list's
		// marks, the board's quick look) calls this after, or the sub-nav
		// disagrees with the bell until the next navigation.
		void set_unread(std::size_t count);

	private:
		Wt::WContainerWidget* m_heading_actions{nullptr};
		// Null only if tasks_screens ever stops listing Notifications.
		Wt::WAnchor*          m_notifications_link{nullptr};
		Wt::WContainerWidget* m_body{nullptr};
	};

	// Resolves a /tasks path to a rendered screen, or nullptr if nothing
	// answers — which routing turns into the site's 404.
	//
	// Callers must already have checked use_task_board; this does not.
	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx);
} // namespace tasks
