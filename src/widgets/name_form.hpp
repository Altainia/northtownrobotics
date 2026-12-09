#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WSignal.h>

#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

// The display name's form (accounts-names spec, "Changing your own name",
// "The coach's override" and "Choosing a name when claiming an account").
//
// add_name_field is the field alone: the rules' hint ("Up to 40 characters.
// No @."), a "Display name" control holding the current name with autocomplete
// and spellcheck off, and the describedby wiring to the hint and the field's
// error. The claim page uses it inside its own form, which posts the password
// and the name together.
//
// name_form is that field as a form of its own, with Save, Cancel and a
// refusal line: My account's popup and /account/name, and Manage's override.
// It holds no rule of its own and knows nothing of whose name it is: the
// host's submit callback saves (user_db::set_display_name, which normalizes,
// checks, writes the history, and answers the stored name or a sentence on a
// refusal), and its stored callback reads the name as stored now. A refusal
// keeps what was typed and says why, on the field and in the summary. A Save,
// the typed name normalized, calls no submit when it holds the stored name
// ("Nothing changed.") or, the stored name having changed since, the name the
// form was drawn with (or last stored): that would put back what someone else
// saved meanwhile, so the form shows the stored name instead, says "This name
// was changed to <stored> since you opened the form.", and from then on is
// drawn with it, so the same name typed again is a choice and saves. A
// success shows the stored name submit answered in the field,
// marks the form saved and emits saved() LAST, so a receiver may close the
// popup holding this form, destroying it. A refusal, likewise, emits
// refused() last, once the form has said why (Manage closes its popup there
// when the account has gone).
//
// Every id is the caller's prefix and a suffix: `<id>-hint`, `<id>-field` (and
// `<id>-field-error`) from add_name_field, then name_form's `<id>-form` (the
// tracked form, dirty_form.hpp), `<id>-summary`, `<id>-save` and
// `<id>-cancel`. Callers use change-name, manage-name and claim-name.
namespace ui
{
	inline constexpr std::string_view name_field_label = "Display name";
	inline constexpr std::string_view name_field_hint  = "Up to 40 characters. No @.";
	// What the form says to a Save holding the name it was drawn with.
	inline constexpr std::string_view name_unchanged_message = "Nothing changed.";
	// What the form says, and shows, when the name was changed since it was
	// drawn and a Save sent the drawn one back.
	std::string name_changed_since_message(const std::string& stored);

	// The labelled field with the hint between its label and the control, appended to `parent`, ids prefixed by
	// `id_prefix` (see the header). Not required: the server's sentences
	// answer an empty name, and no maxlength, which would count UTF-16 units
	// rather than the rules' code points.
	form_field add_name_field(Wt::WContainerWidget* parent, const std::string& id_prefix, const std::string& current);

	// What Cancel is.
	enum class name_form_cancel
	{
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
		// Saves the typed text, answering the name as stored, or the
		// refusal's sentence.
		std::function<std::expected<std::string, std::string>(std::string)> submit;
		// The name as stored now, read at every press; nullopt when there is
		// none to read (the account has gone), and the press then goes to
		// submit, which says so. Empty: the drawn name stands for it.
		std::function<std::optional<std::string>()> stored = {};
		// Run first at every press (ui::actor_check's call-site rule): false
		// when the sign-in has ended, and the press then does nothing at all,
		// because the screen has been retired. Empty: no re-check.
		std::function<bool()> signed_in = {};
		name_form_cancel      cancel    = name_form_cancel::close_dialog;
		// For name_form_cancel::link: one of this site's own paths.
		std::string cancel_path = {};
	};

	class name_form: public Wt::WContainerWidget
	{
	public:
		static constexpr std::string_view label = name_field_label;
		static constexpr std::string_view hint  = name_field_hint;

		explicit name_form(name_form_options options);

		// The stored name, after a save: what submit answered.
		Wt::Signal<std::string>& saved()
		{
			return m_saved;
		}
		// A refusal's sentence, after the form has shown it: emitted last,
		// so a receiver may close the popup holding this form.
		Wt::Signal<std::string>& refused()
		{
			return m_refused;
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
		// The name the field was drawn with, normalized, then the last one
		// stored: a press that sends it back is no change (a coach's rename
		// made since must not be undone by a page left open).
		std::string             m_drawn;
		std::string             m_form_id;
		status_region           m_status;
		form_field              m_field;
		Wt::WPushButton*        m_save{nullptr};
		Wt::Signal<std::string> m_saved;
		Wt::Signal<std::string> m_refused;
	};
} // namespace ui
