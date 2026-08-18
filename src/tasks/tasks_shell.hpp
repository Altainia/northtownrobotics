#pragma once

#include <Wt/WContainerWidget.h>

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
		tasks_shell(screen active, const std::string& title, bool can_manage);

		Wt::WContainerWidget* body() { return m_body; }

	private:
		Wt::WContainerWidget* m_body{nullptr};
	};

	// Resolves a /tasks path to a rendered screen, or nullptr if nothing
	// answers — which routing turns into the site's 404.
	//
	// Callers must already have checked use_task_board; this does not.
	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx);
} // namespace tasks
