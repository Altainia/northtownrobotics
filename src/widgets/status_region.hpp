#pragma once

#include <Wt/WContainerWidget.h>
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
	}

	// A failure. Shown, focused, and announced as an alert. The toast this
	// region last raised is taken down, so a failure never stands beside the
	// success it contradicts ("Removed Sam." and then "…the takedown is not
	// complete"), in the same press or from an earlier one.
	void report(std::string_view message)
	{
		withdraw_own_toast();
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
	void announce(std::string_view message)
	{
		m_summary->hide();
		m_toasted = std::string{message};
		ui::toast(message);
	}

	// Neither speaking — for a handler that is about to decide which.
	void clear() { m_summary->hide(); }

	// For the handful of call sites that need the element itself: setting an
	// id, or a test reaching for it. Prefer report()/announce().
	Wt::WText* summary() const { return m_summary; }

private:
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
	std::string m_toasted; // the words of the last toast announce() raised
};
