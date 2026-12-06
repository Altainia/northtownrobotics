#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WSignal.h>

#include <expected>
#include <functional>
#include <string>
#include <string_view>

#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

// The one form for a display name (accounts-names spec, "Changing your own
// name" and "The coach's override"): a "Display name" field holding the
// current name, the rules' hint, Save, Cancel, and a refusal line. My
// account's popup and /account/name, Manage's override and the claim page all
// build this, so the four ask the same question and refuse the same things.
//
// It holds no rule of its own and knows nothing of whose name it is: the
// host's submit callback saves (user_db::set_display_name, which normalizes,
// checks, writes the history and answers a sentence on a refusal). A refusal
// keeps what was typed and says why, on the field and in the summary; a
// success shows the stored (normalized) name in the field, marks the form
// saved and emits saved() LAST, so a receiver may close the popup holding
// this form, destroying it.
//
// Every id is the caller's `id` and a suffix: `<id>-form` (the tracked form,
// dirty_form.hpp), `<id>-field` (and `<id>-field-error`), `<id>-hint`,
// `<id>-summary`, `<id>-save` and `<id>-cancel`. Callers use change-name,
// manage-name and claim-name.
namespace ui
{
	// What Cancel is.
	enum class name_form_cancel
	{
		// A button whose press emits cancelled() (a question asked in place).
		signal,
		// A close request to the <dialog> the form sits in (dialog.js), which
		// asks "Discard what you've entered?" first when a name was typed.
		close_dialog,
		// A link to `cancel_path` (a page of its own, without JavaScript).
		link,
	};

	struct name_form_options
	{
		// The ids' prefix: a plain id, letters, digits and '-'.
		std::string id;
		// The name the field starts with.
		std::string current;
		// Saves the typed text, answering the refusal's sentence or nothing.
		std::function<std::expected<void, std::string>(std::string)> submit;
		// Run first at every press (ui::actor_check's call-site rule): false
		// when the sign-in has ended, and the press then does nothing at all,
		// because the screen has been retired. Empty: no re-check.
		std::function<bool()> signed_in = {};
		name_form_cancel      cancel    = name_form_cancel::signal;
		// For name_form_cancel::link: one of this site's own paths.
		std::string cancel_path = {};
	};

	class name_form: public Wt::WContainerWidget
	{
	public:
		static constexpr std::string_view label = "Display name";
		static constexpr std::string_view hint  = "Up to 40 characters. No @.";

		explicit name_form(name_form_options options);

		// The stored name, after a save: normalized as user_db stores it.
		Wt::Signal<std::string>& saved()
		{
			return m_saved;
		}
		// Cancel pressed (name_form_cancel::signal only).
		Wt::Signal<>& cancelled()
		{
			return m_cancelled;
		}

		// The form's own summary and live region. A host announces a success
		// here when the form stays (a page), and on its own screen otherwise.
		status_region& status()
		{
			return m_status;
		}

		Wt::WFormWidget* field() const
		{
			return m_field.control;
		}

		// Saves what the field holds now: Save's press, and Enter in the field.
		void submit();

	private:
		name_form_options       m_options;
		std::string             m_form_id;
		status_region           m_status;
		form_field              m_field;
		Wt::WPushButton*        m_save{nullptr};
		Wt::Signal<std::string> m_saved;
		Wt::Signal<>            m_cancelled;
	};
} // namespace ui
