#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "widgets/button.hpp"

namespace Wt
{
	class WLineEdit;
	class WPushButton;
	class WText;
} // namespace Wt

class status_region;

namespace ui
{
	class modal_dialog;

	// One "are you sure?". Every confirmation on the site is one of these,
	// asked in a ui::confirm_popup with JavaScript and laid out in place by
	// ui::add_inline_confirmation without it, with the same ids and words.
	//
	// The safe button comes first and takes the focus, so Enter never
	// performs the action; and a double click on whatever opened the
	// question never answers it, because confirm.js drops a click on either
	// answer that is a burst's second or whose press began before the popup
	// opened (dialog.js does the same for the backdrop). `action_kind`
	// stays destructive for anything that loses work.
	//
	// With `must_type`, the person types that text (a username) to confirm:
	// the field is `<id>-typed`, labelled "Type <text> to confirm.", and the
	// browser (resources/js/confirm.js) keeps the action disabled until the
	// field matches. The server checks typed_matches() on the press
	// regardless — a forged post, or a page without the script — and refuses
	// with "What you typed does not match." in `<id>-typed-error`, which
	// describes the field: the label already says what to type, and saying it
	// again there would be heard twice.
	//
	// Every string here is plain text: a question naming an account holds a
	// name its owner chose.
	struct confirmation
	{
		std::string                                   question;     // the popup's heading
		std::string                                   explanation;  // one or two sentences
		std::string                                   safe_label;   // "Cancel", "Keep", "Keep changes", "Keep editing"
		std::string                                   action_label; // "Delete account"
		button_kind                                   action_kind{button_kind::destructive};
		std::string                                   id;        // DOM ids: <id>-safe, <id>-action, <id>-typed
		std::optional<std::string>                    must_type; // exact text the person types to enable the action
		std::function<void(const std::string& typed)> on_confirm;
		std::function<void()>                         on_cancel; // optional
		// Optional: more than sentences, drawn below the explanation and
		// above the buttons in both forms — a list of what the action
		// changes (the dashboard's re-point names every place). Called once
		// per form drawn; plain text through ui_text like the rest.
		std::function<void(Wt::WContainerWidget* parent)> details;
	};

	// A <dialog> built with its screen; ask() refills and opens it over
	// whatever is open, another popup included.
	//
	// BUILD IT ON THE SCREEN'S FULL RENDER. Wt 4.15 cannot create a <dialog>
	// in an Ajax update (CLAUDE.md), so a widget built later — a task editor
	// in the quick look, a Manage popup's content — never constructs one; it
	// is handed its screen's by pointer or reference. One popup serves every
	// confirmation on its screen: each ask() replaces the last one's content
	// and callbacks, and never rebuilds the <dialog>.
	//
	// Nesting is the browser's: showModal() puts this dialog above an open
	// one, and resources/js/dialog.js gives every event to the innermost
	// dialog holding its target, so this popup's Escape is its own and the
	// popup below stays open. Closing it by its safe button, Escape or its
	// Close returns focus to the control ask() was given; all three call
	// on_cancel, once. The action calls on_confirm, then closes unless
	// on_confirm asked the next question. The safe button's on_cancel may
	// ask again too; an Escape's may not (the dialog is mid-close then).
	class confirm_popup: public Wt::WContainerWidget
	{
	public:
		explicit confirm_popup(const std::string& dialog_id);
		~confirm_popup() override;

		void ask(confirmation c, const Wt::WWidget& opener);
		// A server close: on_cancel is not called (the server chose it).
		void close();
		bool is_open() const;
		// Open, asking the question whose id is `id`.
		bool is_asking(std::string_view id) const;

		// For this question's close only: focus `target` instead of the
		// opener — for an on_confirm that removes the row its opener sat in.
		// Call it from on_confirm (or after ask()).
		void return_focus_to(const Wt::WWidget& target);

		// For an on_confirm that redrew the opener away: this question's close
		// focuses the screen's error summary when it is showing (a refusal
		// says why), else `fallback` (the list's heading, a row's
		// replacement) when given, else the opener as usual. Nothing when the
		// popup is not open — the in-place form, or an on_confirm that asked
		// the next question and closed it. Call it from on_confirm, after the
		// redraw.
		void focus_after(const status_region& status, const Wt::WWidget* fallback);

	private:
		void confirm_pressed();
		void dialog_closed();

		// Takes the question's content out of the dialog (into m_retired),
		// so a closed popup holds none of its words — a deleted account's
		// name among them.
		void retire_fill();

		modal_dialog* m_dialog{nullptr};
		// Questions taken out of the dialog, kept alive until no handler of
		// this popup is running: ask() and close() are called from inside
		// the action's own click, whose button must not be destroyed while
		// its signal is emitting.
		std::vector<std::unique_ptr<Wt::WWidget>> m_retired;
		// How many of this popup's handlers are running.
		int                   m_handling{0};
		Wt::WContainerWidget* m_fill{nullptr};
		Wt::WLineEdit*        m_typed{nullptr};
		Wt::WText*            m_typed_error{nullptr};
		confirmation          m_current;
		// Set while close() runs, so a close the server makes (after the
		// action, or a caller's own) is not read as a cancel.
		bool m_server_closing{false};
	};

	// A question the browser asks and answers alone, with no server half: the
	// leave question (site_shell's #leave-dialog), which
	// resources/js/form_dirty.js opens over a held link or Back. Its answer
	// ids are the script's own, not <id>-safe and <id>-action.
	struct scripted_question
	{
		std::string question;     // the popup's heading
		std::string safe_label;   // "Keep editing"
		std::string safe_id;      // "leave-keep"
		std::string action_label; // "Discard"
		std::string action_id;    // "leave-discard"
		button_kind action_kind{button_kind::destructive};
	};

	struct scripted_answers
	{
		Wt::WPushButton* safe{nullptr};
		Wt::WPushButton* action{nullptr};
	};

	// The <dialog> a confirm_popup asks in, filled once with a question as
	// ask() fills it (the same containers, the safe button first and
	// autofocused, both answers under confirm.js's double-click guard) and
	// left closed. The script opens it; the server never does, and the
	// buttons have no server half: the caller marks them for the script.
	// BUILD IT ON THE FULL RENDER, like a confirm_popup.
	scripted_answers add_scripted_question(Wt::WContainerWidget* parent, const std::string& dialog_id,
	                                       const scripted_question& q);

	// Where the focus goes when an in-place question is drawn.
	enum class inline_focus
	{
		// The caller places it (focus_in_place, or a rebuild that focuses by id).
		none,
		// The safe button, as the popup has it: a press repeated where the
		// opener was, or a held Enter, never confirms.
		safe,
	};

	// The same content in place, for a page without JavaScript (same ids).
	// A must-type action is drawn enabled here, the server's check being the
	// guard; with scripts, confirm.js disables it until the field matches.
	// Returns the container, which the caller removes once either button has
	// been answered; a mismatch on a must-type field is reported inside it.
	Wt::WContainerWidget* add_inline_confirmation(Wt::WContainerWidget* parent, confirmation c,
	                                              inline_focus focus = inline_focus::none);

	// Trimmed equality used by both forms' server-side check: surrounding
	// whitespace ignored, everything else exact (case and inner spaces too).
	bool typed_matches(std::string_view typed, std::string_view expected);
} // namespace ui
