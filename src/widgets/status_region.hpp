#pragma once

#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEnvironment.h>
#include <Wt/WWebWidget.h>
#include <Wt/WText.h>

#include <string>
#include <utility>
#include <string_view>

#include "widgets/form_field.hpp"
#include "widgets/toast.hpp"
#include "widgets/ui_text.hpp"

// How every screen says what just happened, and the rules for which one
// speaks.
//
// A screen has two things to report: a failure, which must interrupt
// (role="alert", shown, focused, so a screen-reader user learns the
// submission failed rather than silently re-reading the fields) and stays in
// place where the reader can consult it; and a success, which must not
// interrupt, and which is a toast (ui::toast, widgets/toast.hpp): said in the
// page's one polite live region and drawn at the foot of the page, never in
// the screen, so nothing moves under the control just pressed.
//
// A success that carries a consequence or an instruction (a revert that left
// images needing a description, a photo kept because a draft uses it) says
// the plain confirmation as a toast and keeps the rest in place: the note
// (announce's second argument), a polite live region under the summary that
// stays shown until the screen next speaks, because a toast fades in seconds
// and the reader may need to act on it later.
//
// THE RULE THE OTHERS MISSED: the two are mutually exclusive on screen.
// announce() hides the summary, so a success after a failure does not leave
// the failure standing beside it. Fifteen screens once held this pair
// independently, and most forgot half of it; this class is that rule made
// structural, so a screen cannot hold the pair without also holding the rule.
class status_region
{
public:
	// Creates the summary as the first child of `parent`. Call before the
	// screen adds its own content, which is the order every screen already
	// used.
	//
	// `with_live_region` is kept for the callers that still pass it: a
	// screen once held a live region of its own for its successes, and a
	// success is now a toast, said in the page's one live region (#toasts),
	// so no screen draws one.
	void attach(Wt::WContainerWidget* parent, std::string_view summary_id, bool with_live_region = true)
	{
		(void)with_live_region;
		m_summary = add_error_summary(parent, std::string{summary_id});
		// The note: empty (and so not drawn, .form-success:empty) until a
		// success with a consequence fills it. Built with the summary, so it
		// is on the page before its words arrive.
		m_note = add_live_region(parent);
		m_note->setId(std::string{summary_id} + "-note");
	}

	// A failure. Shown, focused, and announced as an alert. The toast this
	// region last raised is taken down, so a failure never stands beside the
	// success it contradicts ("Removed Sam." and then "…the takedown is not
	// complete"), in the same press or from an earlier one.
	//
	// `note`, when given, is kept in place under it, as announce()'s is: what
	// the refusal did with the reader's typing (a checklist edit whose item
	// went, its words moved to Add an item).
	void report(std::string_view message, std::string_view note = {})
	{
		withdraw_own_toast();
		set_note(note);
		ui::set_plain_text(m_summary, message);
		m_summary->show();
		m_summary->setFocus();
	}

	// A failure nobody pressed for (a store the browser made as the person
	// typed): shown and announced as an alert, as report() is, but the focus
	// stays where the person is typing. Moving it there would pull it out of
	// the field mid-word, and again at every retry. The same words again are
	// still a change, as for announce(), so a second failure is heard too.
	void alert(std::string_view message)
	{
		withdraw_own_toast();
		const auto current = m_summary->text().toUTF8();
		ui::set_plain_text(m_summary, !m_summary->isHidden() && current == message
		                                ? std::string{message} + std::string{repeat_mark}
		                                : std::string{message});
		m_summary->show();
	}

	// A failure said earlier that no longer holds (a store that failed, then
	// succeeded): the summary is hidden, silently, only while it still says
	// `message` (as alert() or report() left it, a repeat included), so a
	// press's own refusal said since is never taken away. Nothing is
	// announced: a store nobody pressed for has nothing to say when it works.
	void withdraw(std::string_view message)
	{
		if(m_summary->isHidden())
		{
			return;
		}
		const auto current = m_summary->text().toUTF8();
		if(current == message || current == std::string{message} + std::string{repeat_mark})
		{
			m_summary->hide();
		}
	}

	// A success: a toast (ui::toast), and the mirror image of report(): it
	// hides the summary, so a success never stands beside an earlier
	// failure. Nothing is written in the screen. The same words twice are
	// still a change the toast area's live region sends (its repeat mark), so
	// a card that saves on change is heard at every change.
	//
	// `note`, when not empty, is what the reader must act on or remember
	// after the confirmation has faded: kept in place, in the note, until the
	// screen next speaks. An empty one takes down any note said before.
	void announce(std::string_view message, std::string_view note = {})
	{
		m_summary->hide();
		set_note(note);
		m_toasted = std::string{message};
		ui::toast(message);
	}

	// Only a note, with no success or failure to go with it (a press that
	// moved the reader's typing somewhere and has nothing else to say): the
	// summary hidden, the note said in place, as announce()'s is.
	void note_only(std::string_view note)
	{
		m_summary->hide();
		set_note(note);
	}

	// Neither speaking — for a handler that is about to decide which.
	void clear()
	{
		m_summary->hide();
		set_note({});
	}

	// For the handful of call sites that need the element itself: setting an
	// id, or a test reaching for it. Prefer report()/announce().
	Wt::WText* summary() const { return m_summary; }
	// The note (announce's second argument); null before attach().
	Wt::WText* note() const { return m_note; }

private:
	void set_note(std::string_view note)
	{
		if(m_note == nullptr)
		{
			return;
		}
		// The same words again are still a change, so they are heard again.
		const auto current = m_note->text().toUTF8();
		ui::set_plain_text(m_note, !note.empty() && current == note ? std::string{note} + std::string{repeat_mark}
		                                                            : std::string{note});
		// With JavaScript, this response's update may write the words while a
		// modal popup it also closes still makes the page inert, or into a
		// region that is itself new (a popup refilled): either way a screen
		// reader may hear nothing. toast.js empties the note at once and
		// writes the same words again once the response has settled and the
		// region is not behind an open popup, as it does a toast's. Without
		// JavaScript the page is drawn whole, holding them.
		//
		// An emptied note that held words ends any rewrite still waiting
		// (ntrToast.unnote), or the old words would come back on a note Wt
		// believes empty, and so could never empty again.
		auto* const app = Wt::WApplication::instance();
		if(app == nullptr || !app->environment().ajax() || (note.empty() && current.empty()))
		{
			return;
		}
		const auto call = note.empty() ? std::string{"unnote"} : std::string{"note"};
		m_note->doJavaScript("if(window.ntrToast&&window.ntrToast." + call + "){window.ntrToast." + call + "(" +
		                     Wt::WWebWidget::jsStringLiteral(m_note->id(), '\'') + ");}");
	}

	void withdraw_own_toast()
	{
		if(!m_toasted.empty())
		{
			ui::withdraw_toast(std::exchange(m_toasted, {}));
		}
	}

	// U+00A0, appended to a repeated alert (see alert()).
	static constexpr std::string_view repeat_mark{"\u00a0"};

	Wt::WText*  m_summary{nullptr};
	Wt::WText*  m_note{nullptr};
	std::string m_toasted; // the words of the last toast announce() raised
};
