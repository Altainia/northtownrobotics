#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "tasks/review_link.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/render_context.hpp"

namespace tasks
{
	using comment_prefill =
	  std::function<std::optional<std::string>(const review_of& review, int number, const std::string& change)>;

	// The frame every tasks screen renders inside: the page's single <h1>,
	// the sub-navigation, and an empty body the screen fills.
	//
	// The frame owns the <h1> for the reason admin_shell does: one <h1> per
	// page is a site-wide rule and an axe rule, and the failure when a screen
	// forgets it is invisible to whoever is editing that screen.
	class tasks_shell: public Wt::WContainerWidget
	{
	public:
		// The sub-nav is Board, Timeline, Archive and Settings (Settings only
		// for can_manage). Notifications are a page of their own, and their
		// unread count is the bell's alone.
		tasks_shell(screen active, const std::string& title, bool can_manage);

		Wt::WContainerWidget* body() { return m_body; }
		// Beside the heading, opposite it: the board's "+ New task". Null for
		// a screen that draws its own heading (an empty title).
		Wt::WContainerWidget* heading_actions() { return m_heading_actions; }
		// The page's <h1>, or null for a screen that draws its own.
		Wt::WWidget* heading() { return m_heading; }

	private:
		Wt::WWidget*          m_heading{nullptr};
		Wt::WContainerWidget* m_heading_actions{nullptr};
		Wt::WContainerWidget* m_body{nullptr};
	};

	// Resolves a /tasks path to a rendered screen, or nullptr if nothing
	// answers — which routing turns into the site's 404.
	//
	// Callers must already have checked use_task_board; this does not.
	//
	// `prefill` answers /tasks/<id>/comment/<n>/<change> for a review task:
	// the comment box's text for change <change> of the draft's submission
	// <n>, or nullopt (the 404). Empty, every such path is the 404. Injected,
	// so the tasks screens hold nothing of admin/ (northtown_app passes
	// admin::review_comment_prefill).
	std::unique_ptr<Wt::WWidget> render_tasks_screen(const std::string& path, const render_context& ctx,
	                                                 const comment_prefill& prefill = {});

	// Resolves /notifications, or an older page of it without JavaScript
	// (/notifications/before/<id>), to the notifications page: a page of its
	// own with its own <h1>, outside tasks_shell. nullptr (the site's 404)
	// for anything else under the prefix.
	//
	// Callers must already have checked use_task_board; this does not.
	std::unique_ptr<Wt::WWidget> render_notifications_screen(const std::string& path, const render_context& ctx);
} // namespace tasks
