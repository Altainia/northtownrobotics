#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <string>
#include <string_view>

#include "widgets/form_field.hpp"
#include "widgets/ui_text.hpp"

// The two elements every screen uses to say what just happened, and the rules
// for which one speaks.
//
// A screen has exactly two things to report: a failure, which must interrupt
// (role="alert", shown, focused, so a screen-reader user learns the
// submission failed rather than silently re-reading the fields), and a
// success, which must not (role="status" aria-live="polite"). Fifteen screens
// implemented that pair independently — twelve of them with byte-identical
// report() and announce() methods, three more inline — and one of them,
// admin/attachment_review.cpp, got it right where the rest did not.
//
// THE RULE THE OTHERS MISSED: the two are mutually exclusive on screen, so
// each must clear the other. announce() hiding the summary was universal.
// report() clearing the live region was not — and add_live_region never hides
// its element, so on fourteen screens a failure that followed a success
// rendered its error directly beside the success text still sitting there.
// The pair reads as though the action both worked and did not. Reproducible
// before this type existed: on /admin/media, upload an image (announces
// "Uploaded the image for …"), then fail any save.
//
// attachment_review.cpp's own comment is where that reasoning is written out
// at length; this class is that comment made structural, so a screen cannot
// hold the pair without also holding the rule.
class status_region
{
public:
	// Creates the summary and, unless suppressed, the live region — in that
	// DOM order, as the first children of `parent`. Call before the screen
	// adds its own content, which is the order every screen already used.
	//
	// A screen with nothing to confirm (the four list screens, the user
	// admin panel) passes with_live_region=false and simply never calls
	// announce(). report() stays correct either way: it clears a live region
	// that is not there by not having one to clear.
	void attach(Wt::WContainerWidget* parent, std::string_view summary_id, bool with_live_region = true)
	{
		m_summary = add_error_summary(parent, std::string{summary_id});
		m_live    = with_live_region ? add_live_region(parent) : nullptr;
	}

	// A failure. Shown, focused, and announced as an alert.
	void report(std::string_view message)
	{
		// The live region is cleared FIRST, not merely left alone. See the
		// class comment: it survives the rebuild that produced it, so
		// without this a failure renders beside the previous success.
		if(m_live != nullptr)
		{
			ui::set_plain_text(m_live, "");
		}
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
		if(m_live != nullptr)
		{
			ui::set_plain_text(m_live, "");
		}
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

	// A success. Politely announced, and the mirror image of report(): it
	// hides the summary for the same reason report() clears the live region.
	//
	// THE SAME WORDS TWICE ARE STILL A CHANGE. A card that saves on change
	// says "Saved." for every change, and that announcement is its only
	// confirmation; but text set to what it already holds sends the browser
	// nothing, so a screen reader would hear the first "Saved." and never
	// another. A repeat therefore alternates a trailing no-break space,
	// which nobody reads or sees (and Playwright's toHaveText trims), but
	// which is a new text node to the live region.
	void announce(std::string_view message)
	{
		m_summary->hide();
		if(m_live != nullptr)
		{
			const auto current = m_live->text().toUTF8();
			if(current == message)
			{
				ui::set_plain_text(m_live, std::string{message} + std::string{repeat_mark});
			}
			else
			{
				ui::set_plain_text(m_live, message);
			}
		}
	}

	// Neither speaking — for a handler that is about to decide which.
	void clear()
	{
		m_summary->hide();
		if(m_live != nullptr)
		{
			ui::set_plain_text(m_live, "");
		}
	}

	// For the handful of call sites that need the element itself: setting an
	// id, or a test reaching for it. Prefer report()/announce().
	Wt::WText* summary() const { return m_summary; }
	Wt::WText* live() const { return m_live; }

private:
	// U+00A0, appended to a repeated announcement (see announce()).
	static constexpr std::string_view repeat_mark{"\u00a0"};

	Wt::WText* m_summary{nullptr};
	Wt::WText* m_live{nullptr};
};
