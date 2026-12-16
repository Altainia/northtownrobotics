#include "mail_badge.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WText.h>

#include <algorithm>
#include <utility>

#include "attendance/team_clock.hpp"
#include "contact/contact_db.hpp"
#include "paths.hpp"
#include "widgets/date_text.hpp"
#include "widgets/icons.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace contact
{
	namespace
	{
		// The rows the panel previews; the rest are one click away in the
		// inbox. The bell's "newest few".
		constexpr std::size_t panel_cap = 5;

		std::string inbox_path()
		{
			return std::string{paths::admin_path} + "/inbox";
		}
	} // namespace

	std::string mail_badge_name(std::size_t new_count)
	{
		if(new_count == 0)
		{
			return "Contact messages";
		}
		return "Contact messages: " + std::to_string(new_count) + " new";
	}

	mail_badge::mail_badge(contact_db& db, long long viewer_id, const display::date_format& formats,
	                       ui::actor_check check, shown_source shown, focus_away_action focus_away):
	  ui::header_panel{config_for(this, std::move(check))},
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_formats{formats},
	  m_shown{std::move(shown)},
	  m_focus_away{std::move(focus_away)}
	{
		// header_panel asks nothing in its constructor: the first draw is
		// here, once the members above are in place.
		refresh();
	}

	mail_badge::~mail_badge() = default;

	ui::header_panel_config mail_badge::config_for(mail_badge* self, ui::actor_check check)
	{
		return ui::header_panel_config{
		  .id_prefix   = "mail",
		  .glyph       = ui::icon::envelope,
		  .outside_key = "ntMailOutside",
		  .name_for    = [](std::size_t n) { return mail_badge_name(n); },
		  .fill        = [self](Wt::WContainerWidget* panel) { self->build_panel(panel); },
		  .count       = [self] { return self->m_total; },
		  .check       = std::move(check),
		  // Asked only while the icon is shown (live_refresh's own `shown`
		  // comes first): the new messages' aggregate, never the rows.
		  .fingerprint =
		    [self] {
			    const auto summary = self->m_db.new_summary_for(self->m_viewer_id);
			    // The reader's Dates and times too: a format saved in another
			    // tab reaches the session at the tick, and the rows' times
			    // follow it.
			    return std::to_string(summary.count) + ":" + std::to_string(summary.newest_id) + ":" +
			           std::to_string(summary.id_sum) + ":" + std::to_string(static_cast<int>(self->m_formats.order)) +
			           (self->m_formats.clock_24h ? "h24" : "h12");
		    },
		  .load = [self] { self->read_mail(); },
		};
	}

	void mail_badge::read_mail()
	{
		// Asked every time, never cached: whether contact is in use, and
		// whether this session may still read the inbox, can both change
		// while the tab stays open.
		m_loaded_shown = m_shown && m_shown();
		if(m_loaded_shown)
		{
			m_total  = m_db.new_count_for(m_viewer_id);
			m_newest = m_db.newest_new_for(m_viewer_id, panel_cap);
		}
		else
		{
			// Blanked as well as hidden: nothing of the last load is left in
			// the DOM for whoever looks next.
			m_total = 0;
			m_newest.clear();
		}
	}

	void mail_badge::refresh()
	{
		// Asked before anything is redrawn: the focus the browser reported
		// with this event, anywhere in this widget (the toggle, or a row or
		// View inbox in the open panel, all about to leave the page). Only a
		// visible icon can hold it.
		const auto focus_id = Wt::WApplication::instance()->focus();
		const bool focused  = !isHidden() && !focus_id.empty() && findById(focus_id) != nullptr;
		ui::header_panel::refresh(); // read_mail() above, then the redraw
		const bool shown = m_loaded_shown;
		if(!shown)
		{
			// The blank redraw above drew the empty panel's rows; none of
			// them is wanted while the icon is away.
			panel()->clear();
		}
		setHidden(!shown);
		if(!shown && focused && m_focus_away)
		{
			// The icon is leaving the page under the focus; anything focused
			// outside it stays where it is.
			m_focus_away();
		}
	}

	void mail_badge::live_refresh()
	{
		const bool shown = m_shown && m_shown();
		if(shown == isHidden())
		{
			// Appearing or going away: the whole refresh, which hides (and
			// closes) with the focus rule above, or draws it afresh.
			refresh();
			return;
		}
		if(!shown)
		{
			return;
		}
		ui::header_panel::live_refresh();
		if(!m_loaded_shown)
		{
			// Turned off between the question above and the load: hidden
			// now, as refresh() would.
			refresh();
		}
	}

	void mail_badge::build_panel(Wt::WContainerWidget* panel)
	{
		const auto* const zone = attendance::team_zone().value_or(nullptr);

		// A labelled group rather than a heading: the panel sits in the site
		// header, before the page's own <h1>, as the bell's groups do.
		auto* const group = panel->addNew<Wt::WContainerWidget>();
		group->setStyleClass("mail-group");
		group->setAttributeValue("role", "group");
		group->setAttributeValue("aria-labelledby", "mail-heading");

		auto* const heading = ui::add_block(group, "Contact messages", "notification-group-heading");
		heading->setId("mail-heading");

		if(m_newest.empty())
		{
			ui::add_block(group, "No new messages.", "mail-empty");
		}
		else
		{
			auto* const list = group->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");

			for(const auto& notice: m_newest)
			{
				auto* const item = list->addNew<Wt::WContainerWidget>();
				item->setHtmlTagName("li");
				item->setStyleClass("mail-row");

				// One line however long the subject: the link ends in an
				// ellipsis (CSS), and the whole subject stays in the DOM for a
				// screen reader. No title attribute: the message is one click
				// away.
				auto* const link =
				  item->addNew<Wt::WAnchor>(ui::page_link(inbox_path() + "/" + std::to_string(notice.id)));
				link->setStyleClass("mail-subject");
				// Typed by a stranger on the public form: Plain before setText.
				ui::set_plain_text(link, contact::subject_or_placeholder(notice.subject));

				auto* const meta = item->addNew<Wt::WContainerWidget>();
				meta->setStyleClass("mail-meta");
				ui::add_text(meta, notice.sender.empty() ? std::string{"(no name)"} : notice.sender, "mail-sender");
				auto* const when = ui::add_text(meta, ui::short_when(notice.received_at, m_formats, zone), "mail-time");
				when->setHtmlTagName("time");
				// received_at is UTC, so the machine-readable form says so.
				when->setAttributeValue("datetime", notice.received_at.toString("yyyy-MM-ddTHH:mm:ss").toUTF8() + "Z");
			}
		}

		// Always last, whatever the panel holds.
		auto* const inbox = panel->addNew<Wt::WAnchor>(ui::page_link(inbox_path()));
		inbox->setId("mail-view-inbox");
		inbox->setStyleClass("mail-view-inbox");
		ui::set_plain_text(inbox, "View inbox");
	}
} // namespace contact
