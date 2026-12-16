#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>

#include <cstddef>
#include <functional>
#include <string>

#include "widgets/actor_check.hpp"
#include "widgets/icons.hpp"
#include "widgets/outside_press.hpp"

namespace ui
{
	// What a header_panel is: its ids, its icon, and the three questions it
	// asks its host on every refresh().
	struct header_panel_config
	{
		// The toggle is "<id_prefix>-toggle" and the panel "<id_prefix>-panel";
		// the widget's class is "<id_prefix>-badge" and the panel's
		// "<id_prefix>-panel". The bell's prefix is "notification", which is
		// what keeps #notification-toggle and #notification-panel unchanged.
		std::string id_prefix;
		// The drawing on the toggle (ui::icon::bell, ui::icon::envelope).
		icon glyph{icon::bell};
		// ui::outside_press's window_key, letters only, one per kind of panel
		// (the bell's "ntNotifOutside").
		std::string outside_key;
		// The toggle's visually-hidden name and its tooltip, for the count
		// count() just answered. A host whose name has more parts than one
		// total (the bell's) reads them from what it loaded and may ignore the
		// argument.
		std::function<std::string(std::size_t)> name_for;
		// Draws the panel's rows into an emptied panel. Called by refresh(),
		// never by a press, so the rows and the count come from the same load.
		std::function<void(Wt::WContainerWidget*)> fill;
		// The number beside the icon; 0 draws no number.
		std::function<std::size_t()> count;
		// The sign-in re-check a press that opens the panel runs first
		// (ui::actor_check's call-site rule: the open sends the panel's rows).
		actor_check check;
		// What the panel would show, in a few cheap words read without
		// loading the rows (the bell: its unread count, newest and id sum,
		// the attendance notices, the documents count). live_refresh() asks it
		// on every tick and does nothing more while it is what was drawn.
		// Empty: a live_refresh() always loads and redraws.
		std::function<std::string()> fingerprint;
		// Loads what count(), name_for() and fill() read. Asked by refresh()
		// and by a live_refresh() whose fingerprint moved, always AFTER the
		// fingerprint, so a write landing during the load is seen again by
		// the next tick rather than missed. Empty: nothing to load.
		std::function<void()> load;
	};

	// An icon button in the site header with a count beside it and a panel
	// that opens under it: the bell, and the mail icon beside it. One copy of
	// the disclosure, close and focus rules, so the two never drift apart.
	//
	// The button carries aria-expanded; its name is a visually-hidden span and
	// its tooltip (ui::set_icon_button), the count an aria-hidden numeral.
	// A press re-checks the sign-in and, signed out, does nothing more (the
	// tab is already on its way to /members and this widget was retired with
	// the member area). Closing:
	//   - the button again, or an outside press (ui::outside_press): the panel
	//     hides and focus stays where the press put it;
	//   - Escape, bound on this container (the ancestor of both the button and
	//     the panel, so the keypress right after the opening click, while focus
	//     is still on the button, is caught) or close(): the panel hides and
	//     focus returns to the button;
	//   - refresh(): the panel hides WITHOUT moving focus, because the host
	//     refreshes on every navigation and must not pull focus to the header.
	// Every close route disarms the outside-press listener, and so does the
	// destructor.
	//
	// The constructor builds the empty button and panel and asks the host
	// nothing, so a subclass's own members can be what the callbacks read:
	// the host calls refresh() once its sources are ready, and the button has
	// no name until then.
	class header_panel: public Wt::WContainerWidget
	{
	public:
		explicit header_panel(header_panel_config config);
		~header_panel() override;

		header_panel(const header_panel&)            = delete;
		header_panel& operator=(const header_panel&) = delete;

		// Closes the panel without moving focus, then asks count(), name_for()
		// and fill() again: the numeral, the name and the rows are redrawn
		// together. Overrides Wt::WWidget::refresh(): Wt itself calls it on a
		// reload of a live session and on setLocale, so it stays cheap and
		// never moves focus.
		void refresh() override;

		// A tick's refresh (northtown_app::live_refresh_header): asks the
		// fingerprint and, only when it differs from what was drawn, loads and
		// redraws the numeral and the name where they changed. It NEVER closes
		// an open panel or moves the focus: an open panel keeps the rows the
		// person is reading, which are redrawn at its next open; a closed one
		// is redrawn at once. Virtual: the mail icon also appears and goes
		// away by it.
		virtual void live_refresh();

		// Closes the panel and returns focus to the button (Escape's close).
		void close();

		bool is_open() const;

		Wt::WPushButton*      toggle() const { return m_toggle; }
		Wt::WContainerWidget* panel() const { return m_panel; }

		// True while the document-level outside-press listener is installed in
		// the browser: exactly while the panel is open. For tests, which cannot
		// see the JavaScript that was queued.
		bool outside_listener_armed() const { return m_outside.armed(); }

		// Emitted by the browser when a press lands outside this widget while
		// the panel is open. Public so a test can stand in for the browser.
		Wt::JSignal<>& outside_click() { return m_outside.pressed(); }

	private:
		header_panel_config m_config;

		Wt::WPushButton*      m_toggle{nullptr};
		Wt::WContainerWidget* m_panel{nullptr};

		ui::outside_press m_outside;

		// What the last refresh() or live_refresh() drew: the fingerprint read
		// before its load, the name and the numeral on the toggle.
		std::string m_drawn_fingerprint;
		std::string m_drawn_name;
		std::string m_drawn_numeral;
		bool        m_toggle_drawn{false};
		// A live_refresh() loaded while the panel was open: its rows are
		// redrawn at the next open, not under the person reading them.
		bool m_rows_stale{false};

		std::string current_fingerprint() const;
		// Names the toggle and sets its numeral from count() and name_for(),
		// writing them only when they differ from what is drawn.
		void draw_toggle();
		// Empties the panel and asks fill() for its rows.
		void draw_rows();

		// Hides the panel, sets aria-expanded="false" and disarms the
		// listener, without touching focus: every close route's shared half.
		void collapse();
	};
} // namespace ui
