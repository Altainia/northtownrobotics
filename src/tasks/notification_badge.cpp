#include "notification_badge.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <cstddef>

#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"

namespace tasks
{
	namespace
	{
		// "Notifications, 3 unread" — the count spelled out as words, never a
		// bare numeral or a styled dot on its own: a numeral alone says
		// nothing to a screen reader. Matches tasks_shell.cpp's own
		// "(N unread)" wording for the sub-nav link and notifications_view's
		// "You have no unread notifications." sentence for the empty case —
		// the zero-count wording below borrows that exact phrase rather than
		// inventing a second one for the same fact.
		std::string accessible_name(std::size_t unread)
		{
			if(unread == 0)
			{
				return "Notifications, no unread notifications";
			}
			return "Notifications, " + std::to_string(unread) + " unread";
		}
	} // namespace

	notification_badge::notification_badge(task_db& db, long long viewer_id, auth::user_db& users):
	  m_db{db},
	  m_viewer_id{viewer_id},
	  m_users{users}
	{
		setStyleClass("notification-badge");

		// A bell, through the icon system rather than a hand-placed <svg>: the
		// sentence below is its visually-hidden name and its tooltip, and the
		// unread count, when there is one, is an aria-hidden numeral beside
		// the bell. apply_unread() rebuilds all three together.
		m_toggle = ui::add_icon_button(this, ui::icon::bell, accessible_name(0));
		m_toggle->setId("notification-toggle");
		m_toggle->addStyleClass("notification-toggle");
		m_toggle->setAttributeValue("aria-expanded", "false");

		m_panel = addNew<Wt::WContainerWidget>();
		m_panel->setId("notification-panel");
		m_panel->setStyleClass("notification-panel");
		m_panel->hide();

		// One uncapped, newest-first pass feeds both the toggle's count and
		// the panel's rows — see apply_unread's header comment for why this
		// replaced a separate unread_count() plus unread_for(id, 5).
		apply_unread(m_db.unread_for(m_viewer_id, 0));

		m_toggle->clicked().connect([this] {
			const bool opening = m_panel->isHidden();
			if(opening)
			{
				m_panel->show();
				m_toggle->setAttributeValue("aria-expanded", "true");
				arm_outside_listener();
			}
			else
			{
				collapse();
			}
		});

		// A click outside closes the panel WITHOUT moving focus: the person
		// clicked somewhere else on purpose and focus belongs there.
		m_outside_click.connect([this] { collapse(); });

		// Escape closes the panel and returns focus to the toggle button
		// that opened it. Bound on `this` — the container that is the
		// common ancestor of both m_toggle and m_panel — matching
		// board_view.cpp's build_card exactly: right after the click that
		// opens the panel, focus is still on the toggle itself (a sibling of
		// m_panel, not a descendant), so a listener on m_panel alone would
		// miss that keypress. Guarded on the panel actually being open so
		// this does nothing while it is closed.
		keyWentDown().connect([this](const Wt::WKeyEvent& event) {
			if(event.key() == Wt::Key::Escape && !m_panel->isHidden())
			{
				close_panel();
			}
		});
	}

	notification_badge::~notification_badge()
	{
		disarm_outside_listener();
	}

	void notification_badge::arm_outside_listener()
	{
		// A single handler on window: a second arm replaces the first. The
		// handler removes itself before emitting (one-shot, but only on an
		// outside press), ignores events
		// inside this widget (the bell itself included, so clicking it to
		// close does not emit twice), and does nothing if the widget is gone
		// from the DOM.
		m_listener_armed = true;
		doJavaScript(
		  "(function(){var w=window;"
		  "if(w.ntNotifOutside){document.removeEventListener('pointerdown',w.ntNotifOutside,true);}"
		  "var h=function(e){"
		  "var el=" + jsRef() + ";"
		  "if(el&&el.contains(e.target)){return;}"
		  "document.removeEventListener('pointerdown',h,true);if(w.ntNotifOutside===h){w.ntNotifOutside=null;}"
		  "if(!el){return;}"
		  + m_outside_click.createCall({}) + "};"
		  "w.ntNotifOutside=h;document.addEventListener('pointerdown',h,true);})();");
	}

	void notification_badge::disarm_outside_listener()
	{
		if(!m_listener_armed)
		{
			return;
		}
		m_listener_armed = false;
		if(Wt::WApplication::instance() != nullptr)
		{
			Wt::WApplication::instance()->doJavaScript(
			  "(function(){var w=window;if(w.ntNotifOutside){"
			  "document.removeEventListener('pointerdown',w.ntNotifOutside,true);w.ntNotifOutside=null;}})();");
		}
	}

	void notification_badge::collapse()
	{
		disarm_outside_listener();
		m_panel->hide();
		m_toggle->setAttributeValue("aria-expanded", "false");
	}

	void notification_badge::close_panel()
	{
		collapse();
		m_toggle->setFocus(true);
	}

	void notification_badge::refresh()
	{
		// Collapses the panel rather than rebuilding it open — via collapse(),
		// NOT close_panel(): close_panel()'s setFocus(true) is right for
		// Escape, where the member's focus is known to be on the panel they
		// are dismissing, but wrong here. handle_path calls refresh() on
		// EVERY internal path change, including plain navigation to an
		// unrelated page that never touched this badge at all, and yanking
		// focus onto the toggle button on every such navigation would be a
		// worse bug than the staleness this method fixes. Rebuilding the
		// panel in place while it stayed open would carry its own focus
		// hazard anyway: build_panel() below clears and repopulates the
		// panel's own children, so a row the member had focused inside it
		// would be destroyed out from under them mid-navigation. Collapsing
		// first keeps aria-expanded and the hidden panel consistent with
		// each other without touching focus at all.
		collapse();

		// One uncapped, newest-first pass feeds both halves — see
		// apply_unread's header comment.
		apply_unread(m_db.unread_for(m_viewer_id, 0));
	}

	void notification_badge::set_authorized(bool authorized)
	{
		if(!authorized)
		{
			// Blank first, then hide -- see the header comment on why both:
			// hide() alone would leave the previous member's task titles
			// sitting in the DOM, readable by anyone who inspects it or by
			// any later CSS override, until this widget happens to
			// rebuild. apply_unread({}) drives it back to the exact
			// zero-unread state the empty-panel branch already renders for
			// a member with nothing unread, so there is nothing new to
			// reason about on the render side.
			collapse();
			apply_unread({});
			hide();
			return;
		}
		show();
		refresh();
	}

	void notification_badge::apply_unread(const std::vector<notification_entry>& entries)
	{
		// entries.size(), not a separate unread_count() call: unread_for(0)
		// IS the uncapped total, so counting the vector this loop already
		// has in hand is the same number task_db::unread_count would
		// recompute from scratch — without recomputing it. The panel below
		// takes its first five from this same list, so the toggle and the
		// panel are reading the identical query result rather than two
		// independent ones that happen to agree.
		//
		// The numeral is only drawn for a non-zero count: a "0" beside the
		// bell would read as something to look at when there is nothing.
		const auto unread = entries.size();
		ui::set_icon_button(m_toggle, ui::icon::bell, accessible_name(unread), unread == 0 ? std::string{} : std::to_string(unread));

		m_panel->clear();
		build_panel(entries);
	}

	std::string notification_badge::resolve_name(long long actor_id) const
	{
		// One spelling of "this id no longer resolves", shared with every other
		// screen that renders an actor. See auth::display_name_for.
		return auth::display_name_for(m_users, actor_id);
	}

	void notification_badge::build_panel(const std::vector<notification_entry>& all_entries)
	{
		// Newest first, capped at five here (rather than in the query): the
		// panel is a preview, not the full /tasks/notifications screen,
		// which is one click away from every row below. all_entries is
		// already the uncapped, newest-first list apply_unread also counted
		// from, so capping is a plain slice rather than a second query.
		const std::vector<notification_entry> entries{
		  all_entries.begin(), all_entries.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(5, all_entries.size()))};

		if(entries.empty())
		{
			auto* const empty = m_panel->addNew<Wt::WText>();
			empty->setInline(false);
			// Plain before setText: WText defaults to XHTML. Fixed English
			// text here, but the same ordering discipline applies uniformly
			// rather than only where it happens to matter today.
			ui::set_plain_text(empty, "You have no unread notifications.");
			return;
		}

		auto* const list = m_panel->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& entry: entries)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			// A real link, not a click-handler <div> — it works with JS off
			// and it is middle-clickable, the same rule board_view.cpp's
			// cards and notifications_view.cpp's own rows follow.
			auto* const link = item->addNew<Wt::WAnchor>(
			  Wt::WLink(Wt::LinkType::InternalPath, "/tasks/" + std::to_string(entry.task_id)));
			// Format before text: a task title is person-typed. WAnchor's
			// default TextFormat is XHTML, which would let a title
			// containing markup render as that markup instead of literal
			// text — this ordering has shipped wrong four times on this
			// branch already (form_field.hpp's own comment records it).
			ui::set_plain_text(link, entry.task_title);

			auto* const detail = item->addNew<Wt::WText>();
			detail->setInline(false);
			// resolve_name returns a person-typed display name (or the
			// fixed "a removed member" fallback) — Plain before setText,
			// the same ordering as the anchor above.
			ui::set_plain_text(detail, resolve_name(entry.actor_id));
		}
	}

	bool session_wants_notification_badge(bool signed_in, auth::capability_set capabilities)
	{
		return signed_in && auth::can(capabilities, auth::capability::use_task_board);
	}
} // namespace tasks
