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
// A form is tracked (track_dirty): it is dirty in the browser while a field
// differs from what it held when the form was loaded or last cleaned (a field
// typed and put back is clean again), or while the server's own mark
// (mark_changed, mark_restored) stands; a clean or a settle ends both. Its Save button follows it (follow_dirty): disabled with its own
// label, or "Saved ✓" straight after a save, while the form is clean, and
// enabled with its own label once something is typed. After a successful save
// the server says so (mark_saved, or mark_clean when the label stays); after a
// field's change it hears of (an image key typed and left) it asks the browser
// to judge the fields again (recheck_dirty), and after a change the browser
// did not type (an image picked in a popup, a chip added) it marks the form
// itself (mark_changed). Any other
// control whose words follow the form (a status line, a second action) uses
// follow_dirty_label, and
// disable_when_clean when it too has nothing to do on a clean form.
//
// The server renders the clean words and leaves every control enabled, which
// is what a browser without JavaScript keeps: form_dirty.js swaps the label
// and the disabled state in. While a tracked form outside a <dialog> is dirty,
// leaving the page asks first; one inside a <dialog> follows the same marks
// but leaves the question to the popup (ui::modal_dialog).
//
// Typing the server has already stored is "kept" (data-dirty-kept). The
// preview of unsaved changes is such a form for as long as it shows a copy
// (keep_dirty, render_dirty): reloading, closing the tab and Back lose
// nothing and ask nothing, while a link off the page asks, and a confirmed
// one calls the page's own discard function (data-dirty-discard) in place of
// following the link. An editor whose form was restored from a stored copy
// is kept too until the first new typing (mark_restored): it is dirty, so
// its bar offers Save draft, but leaving it asks nothing, because nothing
// would be lost. A link marked exempt_from_leave never asks (Back to
// editing: the editor loads the kept typing again).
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

		// A discard function's name: one of this site's own (ntr…), which is
		// all form_dirty.js will call.
		inline std::string checked_discard_function(std::string_view name)
		{
			bool plain = name.size() > 3 && name.starts_with("ntr");
			for(const char c: name)
			{
				plain = plain && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'));
			}
			if(!plain)
			{
				throw std::invalid_argument("ui dirty form: \"" + std::string{name} +
				                            "\" is not a discard function's name (ntr and letters)");
			}
			return std::string{name};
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

	// A tracked form whose typing the server has stored (see the header):
	// leaving asks only on a link, and a confirmed link calls
	// window[`discard_function`](href) in place of following it. The name
	// must be ntr followed by letters, or std::invalid_argument.
	// A drafted editor's form whose typing is stored as the person goes
	// (working-copy spec): resources/js/working_copy.js stores it, and
	// form_dirty.js's guard for it is reduced to "a store pending or failed"
	// (a link waits for a pending store, then follows; it asks
	// "Your last changes aren't saved yet. Leave anyway?" only after a failed
	// one; beforeunload asks only then; Back flushes and asks nothing). Never
	// data-dirty-form: nothing here compares fields with a baseline.
	inline void track_working(Wt::WWebWidget* form, const std::string& form_id)
	{
		form->setId(detail::checked_form_id(form_id));
		form->setAttributeValue("data-working-copy", "1");
	}

	inline void keep_dirty(Wt::WWebWidget* form, std::string_view discard_function)
	{
		const auto name = detail::checked_discard_function(discard_function);
		form->setAttributeValue("data-dirty-kept", "1");
		form->setAttributeValue("data-dirty-discard", detail::utf8(name));
	}

	// The form's dirty mark as rendered, for a form whose state the server
	// knows when it draws it (the preview, dirty while it shows a copy).
	// A change after the first render goes through mark_changed or
	// mark_clean: an attribute Wt has already sent is not sent again.
	inline void render_dirty(Wt::WWebWidget* form, bool dirty)
	{
		form->setAttributeValue("data-dirty", dirty ? "1" : "0");
	}

	// A link that never asks before leaving a dirty form.
	inline void exempt_from_leave(Wt::WWebWidget* link)
	{
		link->setAttributeValue("data-dirty-exempt", "1");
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

	// The server heard of a field's change (an image key typed and left):
	// the form is judged by its fields as typing is, so a key put back to
	// what it held is no change. Ends a restored form's "kept"
	// (mark_restored) when a field now differs. A pick is mark_changed.
	inline void recheck_dirty(const std::string& form_id)
	{
		detail::send_dirty_call("check", form_id);
	}

	// A change the browser did not type (an image picked in a popup, a chip
	// added, a refused edit drawn again): dirty until a clean or settle,
	// whatever the fields hold. Ends
	// a restored form's "kept" (mark_restored): the change is new.
	inline void mark_changed(const std::string& form_id)
	{
		detail::send_dirty_call("mark", form_id);
	}

	// The form was just filled from typing the server has stored (an
	// editor restored from the person's unsaved copy): dirty, and kept
	// until the first new typing or change, so leaving asks nothing until
	// then. A mark_clean ends it.
	inline void mark_restored(const std::string& form_id)
	{
		detail::send_dirty_call("restore", form_id);
	}
} // namespace ui
