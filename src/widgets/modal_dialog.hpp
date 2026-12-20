#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>
#include <Wt/WSignal.h>
#include <Wt/WText.h>

#include <functional>
#include <string>
#include <utility>

namespace ui
{
	// A native <dialog>, opened modally, labelled by its own heading, with a
	// visible Close button beside it as well as Escape. Every popup on the
	// site is one of these; resources/js/dialog.js does the browser half and
	// _dialog.scss the look (below 48rem it fills the viewport).
	//
	// THE SERVER AND THE BROWSER KEEP ONE OPEN/CLOSED STATE BETWEEN THEM.
	// open() and close() send the script; a close the browser does on its own
	// arrives back as the "dialog-closed" JSignal, which dialog.js emits from
	// the native `close` event. closed() fires exactly once per open, however
	// it closed: a server close() fires it at once, and the browser's own
	// report of that same close is then ignored.
	//
	// CLOSE REQUESTS ARE THE BROWSER'S. Escape, the visible Close button and
	// a click outside the dialog (press and release both on the backdrop) are
	// requests, answered in dialog.js with no server round trip: a clean
	// dialog closes; one with typed work in it asks first, in the close
	// question: a <dialog> of its own (DOM id `<id>-confirm`, heading
	// `<id>-confirm-q` "Discard what you've entered?", buttons `<id>-keep`,
	// focused, and `<id>-discard`), built nested in this one and opened over
	// it with showModal(). Keep editing (or Escape) closes only the question;
	// Discard closes both. "Typed work" is a text control, select or file
	// input whose value differs from the one it held when first touched after
	// the last open() or mark_clean() (typed and erased is no work), or a mark
	// the server made (ntrDialog.dirtyFrom, a choice made with buttons); a
	// control carrying `data-dialog-ignore` (a search box) never counts. A server close() never asks: the server
	// knows the work was used.
	//
	// Focus: on a close, the browser returns focus to the control that had
	// it when the dialog opened, unless return_focus_to() named somewhere
	// else — which a handler must, when the row the opening button sat in is
	// being removed. A target that cannot take focus (a heading) is given
	// tabindex="-1" by the script, at that moment and not before.
	//
	// The dialog's DOM id is `id`; its heading's is `<id>-title` and its Close
	// button's `<id>-close`. Nothing is rendered visibly until open(): a
	// closed <dialog> is display:none in every browser, so without JavaScript
	// this is inert markup, and the controls that open one are replaced by
	// words (ui::scripted_slot) for such a visitor.
	class modal_dialog: public Wt::WContainerWidget
	{
	public:
		modal_dialog(const std::string& id, const std::string& title);

		// Where the popup's own content goes. A caller clears and refills it
		// for each use; the heading, Close button and close question are not
		// inside it.
		Wt::WContainerWidget* content() { return m_content; }

		void set_title(const std::string& title);
		// The heading's words, as set_title (or the constructor) left them.
		std::string title() const { return m_title->text().toUTF8(); }

		// The wide variant (72rem, still the whole viewport on a phone): adds
		// or removes the class `modal-dialog-wide`, whenever it is called,
		// open or closed. A caller sets it for each use of a shared dialog.
		void set_wide(bool wide);

		void open();
		// Closes and fires closed(), when open; a no-op otherwise.
		void close();
		bool is_open() const { return m_open; }

		// Tells the browser that what was typed so far has been used — a step
		// succeeded and the dialog moved on to the next — so a close request
		// closes without asking until something is typed again.
		void mark_clean();

		// Fires for close() and every browser close (Escape, Close, an outside
		// click, Discard) alike, once per open. For a handler that belongs to
		// one use, on_next_close().
		Wt::Signal<>& closed() { return m_closed; }

		// A one-shot handler for the next close, run after closed()'s own
		// slots: what one use of the dialog (a review, a picker) wants done
		// when it ends, without a slot that would have to disconnect itself
		// mid-emit. Setting another replaces it; it is dropped once run.
		void on_next_close(std::function<void()> handler) { m_on_next_close = std::move(handler); }

		// For the next close only: move focus to `target` (by its DOM id)
		// instead of back to the control that opened the dialog. Call it
		// before close(), or from inside a closed() handler — for either kind
		// of close.
		void return_focus_to(const Wt::WWidget& target);
		// The DOM id return_focus_to() named for the next close, or empty.
		const std::string& focus_after_for_test() const { return m_focus_after; }

		// dialog.js's report that the browser closed the dialog itself,
		// carrying the open_serial() of the open it closed. A report for an
		// earlier open is ignored: native close events are delivered
		// asynchronously, so a close() and an open() in one response can see
		// the first close reported while the second use is showing. Public so
		// a test can deliver it; nothing else should emit it.
		Wt::JSignal<int>& browser_closed() { return m_browser_closed; }

		// Which open() this is: incremented by every open.
		int open_serial() const { return m_open_serial; }

	private:
		void finish_close(bool browser_already_closed);
		void browser_reported_close(int serial);

		Wt::WText*            m_title{nullptr};
		Wt::WContainerWidget* m_content{nullptr};
		Wt::JSignal<int>      m_browser_closed;
		// Client-only clicks: Close, and the confirmation's two buttons.
		Wt::Signal<>          m_closed;
		std::function<void()> m_on_next_close;
		std::string           m_focus_after;
		bool                  m_open{false};
		int                   m_open_serial{0};
	};

	// A choice made with buttons (an assignee's chip, a checklist item's Add),
	// which dialog.js never sees as typing: while `due`, the innermost open
	// popup holding `anchor` (which must carry an id of its own) holds work
	// (ntrDialog.dirtyFrom); once not, that mark is withdrawn and the popup is
	// judged by its fields again, their baselines kept (undirtyFrom). Nothing
	// outside an open popup, as on the task page. A popup has one such mark,
	// so ONE owner calls this, deciding `due` from everything it stands for:
	// two callers would withdraw each other's. The mark is widget-level JS on
	// `anchor`, which Wt sends after the JS of shallower widgets in the same
	// response: a `due` mark queued in the same event as the dialog's own
	// mark_clean() runs AFTER the clean, so an owner that cleans must send its
	// final mark_popup_work last, once its state is what it will stay.
	void mark_popup_work(Wt::WWidget& anchor, bool due);
} // namespace ui
