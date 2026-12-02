#pragma once

#include <Wt/WApplication.h>
#include <Wt/WPushButton.h>
#include <Wt/WString.h>
#include <Wt/WWebWidget.h>

#include <stdexcept>
#include <string>
#include <string_view>

// "Nothing to save": the server's half of resources/js/form_dirty.js.
//
// A form is tracked (track_dirty): typing inside it marks it dirty in the
// browser. Its Save button follows it (follow_dirty): disabled with its own
// label, or "Saved ✓" straight after a save, while the form is clean, and
// enabled with its own label once something is typed. After a successful save
// the server says so (mark_saved, or mark_clean when the label stays); after a
// change the browser did not type (an image picked in a popup) it marks the
// form itself (mark_changed). Any other control whose words follow the form (a
// status line, a second action) uses follow_dirty_label, and
// disable_when_clean when it too has nothing to do on a clean form.
//
// The server renders the clean words and leaves every control enabled, which
// is what a browser without JavaScript keeps: form_dirty.js swaps the label
// and the disabled state in. While a tracked form outside a <dialog> is dirty,
// leaving the page asks first; one inside a <dialog> follows the same marks
// but leaves the question to the popup (ui::modal_dialog).
//
// A form id is written into a JavaScript string, so it must be a plain id
// (letters, digits, '_' and '-'); anything else is refused with
// std::invalid_argument, the way ui::add_disclosure refuses a class name.
//
// Header-only, for ui_text.hpp's reason.
namespace ui
{
	// What a Save button reads straight after a successful save.
	inline constexpr std::string_view saved_label = "Saved ✓";

	namespace detail
	{
		inline const std::string& checked_form_id(const std::string& form_id)
		{
			bool plain = !form_id.empty();
			for(const char c: form_id)
			{
				plain = plain && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
				                  c == '_' || c == '-');
			}
			if(!plain)
			{
				throw std::invalid_argument("ui dirty form: \"" + form_id + "\" is not a plain element id");
			}
			return form_id;
		}

		inline Wt::WString utf8(std::string_view text)
		{
			return Wt::WString::fromUTF8(std::string{text});
		}

		// window.ntrFormDirty.<call>('<id>'), when there is an application
		// to send it through (never in a unit test without one).
		inline void send_dirty_call(std::string_view call, const std::string& form_id)
		{
			const std::string& id = checked_form_id(form_id);
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->doJavaScript("window.ntrFormDirty&&window.ntrFormDirty." + std::string{call} + "('" + id + "');");
			}
		}
	} // namespace detail

	// Gives `form` its id and data-dirty-form: typing inside it marks it.
	inline void track_dirty(Wt::WWebWidget* form, const std::string& form_id)
	{
		form->setId(detail::checked_form_id(form_id));
		form->setAttributeValue("data-dirty-form", "1");
	}

	// `control`'s text follows the form: `dirty_label` while it holds unsaved
	// typing, `clean_label` otherwise. The server should render
	// `clean_label` as the control's own text.
	inline void follow_dirty_label(Wt::WWebWidget*    control,
	                               const std::string& form_id,
	                               std::string_view   dirty_label,
	                               std::string_view   clean_label)
	{
		control->setAttributeValue("data-dirty-for", detail::checked_form_id(form_id));
		control->setAttributeValue("data-dirty-label", detail::utf8(dirty_label));
		control->setAttributeValue("data-clean-label", detail::utf8(clean_label));
	}

	// `control` (already following a form) is disabled while that form is
	// clean, when `disabled` (an enabled-while-clean control says false, so a
	// rebuilt one keeps the attribute form_dirty.js reads); focus on it when
	// it is disabled goes to the element `focus_id` names.
	inline void disable_when_clean(Wt::WWebWidget* control, std::string_view focus_id, bool disabled = true)
	{
		control->setAttributeValue("data-clean-disabled", disabled ? "1" : "0");
		control->setAttributeValue("data-dirty-focus", detail::utf8(focus_id));
	}

	// A Save button: `label` while the form is dirty, and while it is clean
	// disabled and reading `label`, or saved_label when `just_saved`.
	inline void follow_dirty(Wt::WPushButton*   save,
	                         const std::string& form_id,
	                         std::string_view   label,
	                         std::string_view   focus_id,
	                         bool               just_saved = false)
	{
		follow_dirty_label(save, form_id, label, just_saved ? saved_label : label);
		disable_when_clean(save, focus_id);
	}

	// After a successful save: the form is clean and `save` reads saved_label
	// until the next change. `save` may be null (the form is still cleaned).
	inline void mark_saved(Wt::WPushButton* save, const std::string& form_id)
	{
		// Checked before the button is touched, so a refused id changes nothing.
		detail::checked_form_id(form_id);
		if(save != nullptr)
		{
			save->setAttributeValue("data-clean-label", detail::utf8(saved_label));
		}
		detail::send_dirty_call("clean", form_id);
	}

	// The form is clean, its controls keeping the clean labels they carry (a
	// rebuild, a discard: nothing was just saved).
	inline void mark_clean(const std::string& form_id)
	{
		detail::send_dirty_call("clean", form_id);
	}

	// The server found nothing unsaved after a field's change (typed, then
	// put back): clean, unless the browser holds typing since its last change
	// event, which the server has not seen yet. Never after a save or a
	// discard, which use mark_saved / mark_clean.
	inline void settle_clean(const std::string& form_id)
	{
		detail::send_dirty_call("settle", form_id);
	}

	// A change the browser did not type (an image picked in a popup).
	inline void mark_changed(const std::string& form_id)
	{
		detail::send_dirty_call("mark", form_id);
	}
} // namespace ui
