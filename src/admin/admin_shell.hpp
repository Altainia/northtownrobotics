#pragma once

#include <Wt/WContainerWidget.h>

#include <memory>
#include <string>

#include "admin/admin_routes.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// The frame every admin screen renders inside: the page's single <h1>,
	// the sub-navigation, and an empty body the screen fills.
	//
	// The frame owns the <h1> rather than leaving it to each screen. One <h1>
	// per page is a site-wide rule and an axe rule, and the failure mode when
	// a screen forgets it is invisible to anyone editing that screen.
	class admin_shell: public Wt::WContainerWidget
	{
	public:
		explicit admin_shell(screen active, const std::string& title);

		// Where the screen's own content goes. The shell has already emitted
		// the <h1>, so a screen's own headings start at <h2>.
		Wt::WContainerWidget* body()
		{
			return m_body;
		}

	private:
		Wt::WContainerWidget* m_body{nullptr};
	};

	// Resolves an /admin path to a rendered screen, or nullptr if no screen
	// answers on it — which routing turns into the site's 404.
	//
	// Path parsing lives here rather than in each editor so there is one
	// place that decides what /admin/<anything> means. Callers must already
	// have checked the capability: this function does not.
	std::unique_ptr<Wt::WWidget> render_admin_screen(const std::string& path, const render_context& ctx);
} // namespace admin
