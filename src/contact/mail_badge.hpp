#pragma once

#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "contact/contact.hpp"
#include "display/date_format.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/header_panel.hpp"

class contact_db;

namespace contact
{
	// The mail icon beside the bell in the site header: the viewer's own new
	// contact messages (unhandled, with no read mark of theirs: the inbox's
	// per-person "New"), never the unhandled count, and never in the bell.
	//
	// The button, the panel under it, the closes (the button, an outside
	// press, Escape) and where focus goes, the count beside the icon and the
	// re-check at a press are ui::header_panel's (prefix "mail", so
	// #mail-toggle and #mail-panel). This class is the mail icon's own half:
	// what it loads, its name, and its rows.
	//
	// Its panel is the group "Contact messages": the newest five new
	// messages, each its sender, its subject (a link to that message in the
	// inbox) and when it arrived; "No new messages." when there are none; then
	// "View inbox" (#mail-view-inbox), always.
	//
	// `shown` is asked on every refresh() and decides whether the icon is on
	// the page at all: northtown_app answers "this session is still the member
	// it was built for, still holds administer_site, and contact is in use"
	// (contact::contact_in_use). False hides the icon AND blanks it, closing
	// any open panel, so a coach whose contact page is unpublished in another
	// tab finds the icon gone at their next navigation with nothing left
	// behind; true shows it again.
	//
	// northtown_app calls refresh() on every internal path change and after a
	// screen marks a message read, as it does the bell's.
	class mail_badge: public ui::header_panel
	{
	public:
		using shown_source = std::function<bool()>;
		// Moves the focus somewhere visible: called by refresh() only when
		// the icon hides while the focus is inside it (its toggle, or a row or
		// View inbox in its open panel), which would
		// otherwise fall to <body>. northtown_app's sends it to the bell's
		// toggle when the bell is shown, else the page's heading.
		using focus_away_action = std::function<void()>;

		mail_badge(contact_db& db, long long viewer_id, const display::date_format& formats, ui::actor_check check,
		           shown_source shown, focus_away_action focus_away = {});
		~mail_badge() override;

		// Asks `shown`; hidden, the icon is emptied and hidden, else the count
		// and the newest rows are loaded again. Either way the panel collapses
		// WITHOUT moving focus (header_panel::refresh()), except that an icon
		// hiding with the focus inside it (as the browser last reported it)
		// calls `focus_away`.
		void refresh() override;

		// A tick's refresh: asks `shown` first. An icon appearing or going
		// away is a refresh() (with its focus rule: a hidden icon has no
		// panel to keep open); one staying hidden reads nothing more; one
		// staying shown is header_panel::live_refresh(), which renames it
		// only when new_summary_for moved and never closes its open panel.
		void live_refresh() override;

	private:
		contact_db& m_db;
		long long   m_viewer_id{0};
		// northtown_app's m_formats, recomputed in place on a Dates and times
		// save, so a refresh() shows the new choice.
		const display::date_format& m_formats;
		shown_source                m_shown;
		focus_away_action           m_focus_away;

		// The last load: whether the icon is shown, the uncapped count and
		// the rows the panel shows.
		bool                        m_loaded_shown{false};
		std::size_t                 m_total{0};
		std::vector<contact_notice> m_newest;

		// Static, because it runs in the base initializer, before `self` is
		// constructed (notification_badge::config_for's reason).
		static ui::header_panel_config config_for(mail_badge* self, ui::actor_check check);

		// header_panel_config::load (never Wt's virtual load()): asks `shown`, then the count and the
		// newest rows, or blanks them.
		void read_mail();

		void build_panel(Wt::WContainerWidget* panel);
	};

	// The icon's accessible name and its tooltip: "Contact messages" at zero,
	// "Contact messages: 3 new" otherwise.
	std::string mail_badge_name(std::size_t new_count);
} // namespace contact
