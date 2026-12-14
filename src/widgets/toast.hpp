#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Toasts: a confirmation of an action taken ("Saved.", "Added Sam."), said
// at the foot of the page (with JavaScript; without, where the page opens)
// rather than in the widget that was changed, so nothing on the page moves
// under the pointer.
//
// site_shell builds ONE area per page, on the full render (#toasts): a polite
// live region (role="status", #toasts-live), which is what a screen reader
// hears, and the list the toasts are drawn in (#toast-list), each toast an
// aria-hidden copy of the words (.toast-text) and an X (.toast-dismiss, an
// icon button named "Dismiss notification"). The live region is built with
// the page, never in an Ajax update, so it is announced reliably.
//
// resources/js/toast.js does the rest in the browser: the list becomes a
// popover="manual" shown in the top layer (inside the innermost open modal
// <dialog>, so a toast raised over a popup is above it and clickable, the
// live region going with it so a popup's inert page does not silence it),
// the timers (about 5 seconds for one, about 2 for the older ones while
// several are shown), the pause while the pointer is over a toast or the
// focus is in it, Escape, and the X returning the focus to where it was.
//
// Without JavaScript a toast is drawn with the page, in its flow before
// <main> (the area is built there), and stays until the next navigation; its
// X is a button whose post removes it. It is not fixed at the foot of the
// page: nothing fades it there, so it would cover controls for good.
//
// Only a confirmation is a toast. A refusal, a field's error, a summary of
// problems or instructions stay where the reader can consult them
// (status_region::report, alert, field errors).
namespace ui
{
	class toast_area: public Wt::WContainerWidget
	{
	public:
		// At most this many are drawn; a new one beyond it removes the oldest.
		static constexpr std::size_t max_shown = 3;

		toast_area();

		// Says `message` in the live region (the same words twice are still
		// a change: the repeat mark, as status_region::announce has it) and
		// draws it as a toast, newest last. The same words already shown are
		// moved to the end rather than drawn twice.
		void show_message(std::string_view message);

		// Removes every toast and empties the live region.
		void clear();

		// Takes down the toast saying `message`, and empties the live region
		// while it still says it: a failure said since contradicts it.
		void withdraw(std::string_view message);

		Wt::WText* live() const { return m_live; }

		// What the live region was last told to say, the repeat mark included
		// (empty when nothing, or nothing since a clear). With JavaScript the
		// words reach the region through toast.js, never Wt's own update, so
		// live()'s text holds only what a page drawn without scripts showed.
		const std::string& said() const { return m_said; }

	private:
		struct entry
		{
			std::string           text;
			std::string           path; // the internal path it was raised on
			Wt::WContainerWidget* widget{nullptr};
		};

		void remove_entry(Wt::WContainerWidget* widget);
		void drop_before(const std::string& path);
		void set_said(const std::string& words, bool all = false);

		Wt::WText*            m_live{nullptr};
		std::string           m_said;
		Wt::WContainerWidget* m_list{nullptr};
		std::vector<entry>    m_entries;
		// Toasts removed since the last one was raised (see remove_entry).
		std::vector<std::unique_ptr<Wt::WWidget>> m_retired;
	};

	// Raises a toast in the current application's toast area. Nothing when
	// there is none (a unit test that builds a screen without site_shell).
	void toast(std::string_view message);

	// Takes every toast down: a sign-in ended in this event
	// (northtown_app::end_sign_in), so nothing the screen confirmed before
	// the re-check found it is carried to the sign-in page. Nothing when there
	// is no area.
	void clear_toasts();

	// toast_area::withdraw on the current application's area. Nothing when
	// there is none.
	void withdraw_toast(std::string_view message);
} // namespace ui
