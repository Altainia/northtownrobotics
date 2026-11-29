#include "modal_dialog.hpp"

#include <string>

#include <Wt/WApplication.h>
#include <Wt/WPushButton.h>
#include <Wt/WWebWidget.h>

#include "build_version.hpp"
#include "widgets/icons.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	namespace
	{
		void require_dialog_script()
		{
			// Idempotent per URL; site_shell requires it too, and a dialog
			// built outside the shell (a test, a future screen) must not
			// depend on that.
			if(auto* const app = Wt::WApplication::instance())
			{
				app->require("/js/dialog.js?v=" BUILD_VERSION);
			}
		}

		std::string literal(const std::string& value)
		{
			return Wt::WWebWidget::jsStringLiteral(value);
		}

	} // namespace

	modal_dialog::modal_dialog(const std::string& id, const std::string& title):
	  m_browser_closed{this, "dialog-closed"}
	{
		setHtmlTagName("dialog");
		setId(id);
		setStyleClass("modal-dialog");
		setAttributeValue("aria-labelledby", id + "-title");

		auto* const header = addNew<Wt::WContainerWidget>();
		header->setStyleClass("modal-dialog-header");
		m_title = add_heading(header, "h2", title);
		m_title->setId(id + "-title");

		// Close is a close REQUEST, which the browser answers: it closes a
		// clean dialog, and asks first in one with typed work in it. So the
		// click has no server half; the close, when it happens, is reported
		// back through m_browser_closed as Escape's is.
		auto* const close_button = add_icon_button(header, icon::close, "Close");
		close_button->setId(id + "-close");
		// Answered by dialog.js through one listener on the document, from
		// this attribute — not by a client function Wt defines for the
		// button: one defined during a page's first, plain-HTML render never
		// reaches the browser, so after a page load (rather than an update)
		// Close, Keep editing and Discard did nothing at all.
		close_button->setAttributeValue("data-dialog-action", "request-close");

		// The discard confirmation, hidden until dialog.js shows it. Its copy
		// and markup are here so they go through the text helpers; the
		// script only shows, hides and focuses.
		auto* const strip = addNew<Wt::WContainerWidget>();
		strip->setId(id + "-confirm");
		strip->setStyleClass("modal-dialog-confirm");
		strip->setAttributeValue("role", "group");
		strip->setAttributeValue("aria-labelledby", id + "-confirm-q");
		strip->setAttributeValue("hidden", "hidden");
		auto* const question = add_paragraph(strip, "Discard what you've entered?");
		question->setId(id + "-confirm-q");
		question->setAttributeValue("aria-live", "polite");
		auto* const actions = strip->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("modal-dialog-confirm-actions");
		const auto add_strip_button = [actions](const std::string& button_id, const std::string& label,
		                                        const std::string& style, const std::string& action)
		{
			auto* const button = actions->addNew<Wt::WPushButton>();
			button->setId(button_id);
			button->setStyleClass(style);
			button->setAttributeValue("type", "button");
			set_plain_text(button, label);
			button->setAttributeValue("data-dialog-action", action);
		};
		add_strip_button(id + "-keep", "Keep editing", "button button-primary", "keep");
		add_strip_button(id + "-discard", "Discard", "button", "discard");

		m_content = addNew<Wt::WContainerWidget>();
		m_content->setStyleClass("modal-dialog-body");

		// Connected here, before anything renders, so the signal is exposed
		// and Wt accepts the browser's emit of it.
		m_browser_closed.connect(this, &modal_dialog::browser_reported_close);

		require_dialog_script();
	}

	void modal_dialog::set_title(const std::string& title)
	{
		set_plain_text(m_title, title);
	}

	void modal_dialog::set_wide(bool wide)
	{
		toggleStyleClass("modal-dialog-wide", wide);
	}

	void modal_dialog::open()
	{
		m_open = true;
		++m_open_serial;
		m_focus_after.clear();
		// The callback is the JSignal's own call, so dialog.js need not know
		// Wt's versioned scope name ("Wt4_15_0") to report a close. It
		// carries this open's serial, so a late report of an earlier open's
		// close cannot close this one.
		doJavaScript("ntrDialog.open(" + literal(id()) + ",function(){" +
		             m_browser_closed.createCall({std::to_string(m_open_serial)}) + "});");
	}

	void modal_dialog::mark_clean()
	{
		doJavaScript("ntrDialog.clean(" + literal(id()) + ");");
	}

	void modal_dialog::close()
	{
		finish_close(false);
	}

	void modal_dialog::return_focus_to(const Wt::WWidget& target)
	{
		m_focus_after = target.id();
	}

	void modal_dialog::browser_reported_close(int serial)
	{
		if(serial != m_open_serial)
		{
			return;
		}
		finish_close(true);
	}

	void modal_dialog::finish_close(bool browser_already_closed)
	{
		if(!m_open)
		{
			// The browser's report of a close the server already made.
			return;
		}
		m_open = false;

		// closed() FIRST, so a handler can still name a focus target for this
		// very close (return_focus_to) before the script that applies it is
		// sent.
		m_closed.emit();
		if(auto handler = std::exchange(m_on_next_close, {}); handler)
		{
			handler();
		}

		const auto focus = std::exchange(m_focus_after, std::string{});
		if(browser_already_closed)
		{
			// The browser has already returned focus to the opener; move it
			// on only if a handler asked.
			if(!focus.empty())
			{
				doJavaScript("ntrDialog.focus(" + literal(focus) + ");");
			}
			return;
		}
		doJavaScript("ntrDialog.close(" + literal(id()) + "," + literal(focus) + ");");
	}
} // namespace ui
