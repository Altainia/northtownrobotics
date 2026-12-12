#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>

#include "admin/admin_routes.hpp"
#include "auth/session_data.hpp"
#include "widgets/render_context.hpp"
#include "widgets/status_region.hpp"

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
		// `access` is the viewer's (access_of): the Content tab leads to
		// content_landing for it, and is left out when there is none. No
		// default, so a screen that forgets its viewer does not compile.
		admin_shell(screen active, const std::string& title, admin_access access);

		// Where the screen's own content goes. The shell has already emitted
		// the <h1>, so a screen's own headings start at <h2>.
		Wt::WContainerWidget* body() { return m_body; }

		// The Inbox tab's count: "Inbox" and a badge holding N, with
		// " unhandled" after it for a screen reader only, so the tab is
		// announced "Inbox 2 unhandled" while it shows "Inbox (2)" as a
		// badge; plain "Inbox" with none. render_admin_screen sets it on
		// every screen it builds — the tab is the same nav everywhere, so
		// its count must agree everywhere — and the inbox detail sets it
		// again after a mark, so the tab follows the press rather than the
		// next navigation.
		//
		// A setter rather than a constructor argument because the shell
		// itself holds no store: fifteen screens construct it, and none of
		// them but the inbox's has any reason to know the contact domain
		// exists.
		void set_inbox_unhandled(std::size_t unhandled);

		// Drops the tabs this viewer could not open: Terminals for anyone
		// who is not an admin by role (a coach following it gets the site's
		// 404), Accounts without manage_users, every screen may_open refuses
		// a drafter or an uploader. Called by the render_* entry points
		// below; a shell nobody calls it on shows every tab. The Content tab
		// is the constructor's, from the access it was given.
		void set_viewer(const auth::session_data& viewer);

		// A container beside the <h1>, opposite it at the end of the row,
		// for a screen's primary action ("+ Create account"). Made on first
		// use, so a screen that asks for none renders exactly as before.
		Wt::WContainerWidget* heading_actions();

	protected:
		// The screen's error summary and live region, created as the first
		// children of body() — the order every screen already used when each
		// built its own pair.
		//
		// Here rather than in each screen because twelve screens defined
		// byte-identical report() and announce() methods over identical
		// member pairs, and eleven of the twelve were missing the same line.
		// See widgets/status_region.hpp for which line and what it costs.
		void attach_status(std::string_view summary_id, bool with_live_region = true)
		{
			m_status.attach(m_body, summary_id, with_live_region);
		}

		void report(std::string_view message) { m_status.report(message); }
		void announce(std::string_view message) { m_status.announce(message); }

		status_region&       status() { return m_status; }
		const status_region& status() const { return m_status; }

		// The page's <h1>: a focus target of last resort.
		Wt::WWidget* heading() { return m_heading; }

	private:
		Wt::WContainerWidget* m_body{nullptr};
		Wt::WText*            m_heading{nullptr};
		Wt::WContainerWidget* m_heading_actions{nullptr};
		// Each tab's <li>, in admin_screens order, so set_viewer can take
		// one out; null for a content tab when the second row is not drawn.
		std::array<Wt::WContainerWidget*, admin_screens.size()> m_tabs{};
		Wt::WAnchor*                                            m_inbox_link{nullptr};
		status_region                                           m_status;
	};

	// Resolves an /admin path to a rendered screen, or nullptr if no screen
	// answers on it — which routing turns into the site's 404.
	//
	// Path parsing lives here rather than in each editor so there is one
	// place that decides what /admin/<anything> means. Callers must already
	// have checked the capability: this function does not.
	std::unique_ptr<Wt::WWidget> render_admin_screen(const std::string& path, const render_context& ctx);

	// /attendance/terminals, in the same frame and with the same Inbox count
	// as every /admin screen. Callers must already have checked the viewer is
	// an admin by role; nullptr with no attendance store.
	std::unique_ptr<Wt::WWidget> render_terminals_screen(const render_context& ctx);

	// /admin/accounts and everything under it (admin/accounts_view.hpp's
	// make_accounts_screen), in the admin frame with the same Inbox count;
	// nullptr for a path no accounts screen answers. Callers must already
	// have checked manage_users.
	std::unique_ptr<Wt::WWidget> render_accounts_screen(const std::string& path, const render_context& ctx);
} // namespace admin
