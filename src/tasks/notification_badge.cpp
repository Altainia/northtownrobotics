#include "notification_badge.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WEvent.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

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

		// unread_count, not unread_for(id, 0).size() and not
		// unread_for(id, 5).size(): the count must reflect the TOTAL even
		// when the panel below shows only five of them, and unread_count is
		// deliberately the same computation as the uncapped unread_for so
		// the two can never disagree.
		const auto count = m_db.unread_count(m_viewer_id);

		m_toggle = addNew<Wt::WPushButton>();
		m_toggle->setId("notification-toggle");
		m_toggle->setStyleClass("notification-toggle");
		// WPushButton's default text format is already Plain (unlike
		// WText/WAnchor, which default to XHTML) — no ordering hazard here,
		// but the string is fixed English text anyway, never person-typed.
		m_toggle->setText(accessible_name(count));
		m_toggle->setAttributeValue("aria-expanded", "false");

		m_panel = addNew<Wt::WContainerWidget>();
		m_panel->setId("notification-panel");
		m_panel->setStyleClass("notification-panel");
		m_panel->hide();

		build_panel();

		m_toggle->clicked().connect([this] {
			const bool opening = m_panel->isHidden();
			m_panel->setHidden(!opening);
			m_toggle->setAttributeValue("aria-expanded", opening ? "true" : "false");
		});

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

	void notification_badge::collapse()
	{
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

		// unread_count, not a cheaper cached count: see the constructor's
		// own comment — the badge total and the panel's list must never
		// disagree, and that is only true if both come from task_db fresh,
		// every time.
		const auto count = m_db.unread_count(m_viewer_id);
		m_toggle->setText(accessible_name(count));

		m_panel->clear();
		build_panel();
	}

	std::string notification_badge::resolve_name(long long actor_id) const
	{
		const auto user = m_users.find_user_by_id(actor_id);
		return user.has_value() ? user->display_name : std::string{"a removed member"};
	}

	void notification_badge::build_panel()
	{
		// Newest first, capped at five: the panel is a preview, not the full
		// /tasks/notifications screen, which is one click away from every
		// row below.
		const auto entries = m_db.unread_for(m_viewer_id, 5);

		if(entries.empty())
		{
			auto* const empty = m_panel->addNew<Wt::WText>();
			empty->setInline(false);
			// Plain before setText: WText defaults to XHTML. Fixed English
			// text here, but the same ordering discipline applies uniformly
			// rather than only where it happens to matter today.
			empty->setTextFormat(Wt::TextFormat::Plain);
			empty->setText("You have no unread notifications.");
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
			link->setTextFormat(Wt::TextFormat::Plain);
			link->setText(Wt::WString::fromUTF8(entry.task_title));

			auto* const detail = item->addNew<Wt::WText>();
			detail->setInline(false);
			// resolve_name returns a person-typed display name (or the
			// fixed "a removed member" fallback) — Plain before setText,
			// the same ordering as the anchor above.
			detail->setTextFormat(Wt::TextFormat::Plain);
			detail->setText(Wt::WString::fromUTF8(resolve_name(entry.actor_id)));
		}
	}

	bool session_wants_notification_badge(bool signed_in, auth::capability_set capabilities)
	{
		return signed_in && auth::can(capabilities, auth::capability::use_task_board);
	}
} // namespace tasks
