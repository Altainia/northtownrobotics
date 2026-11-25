#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>

#include <string>
#include <vector>

#include "admin/media_worklist.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	// The key an image is added under: a select of the keys something refers
	// to that the image list does not have yet (each labelled with where it is
	// used), plus "Another key…", which reveals a text field. Choosing a
	// missing key is what resolves that missing image in the same step.
	//
	// Callers: the dashboard's "Add to image list" review, and the picker's
	// adopt step. It only builds controls and reads them back; the adoption
	// rules (alt text, a taken key refused) stay adopt_unlisted_file's.
	class key_chooser
	{
	public:
		// Builds a labelled <select> ("Key") and a "New key" text field, hidden
		// until "Another key…" is chosen, inside `parent`; ids
		// `<id_prefix>-key-select` and `<id_prefix>-key-other`. Options:
		// "Choose a key…" (value ""), one per missing key labelled
		// "<key> — <where used>", then "Another key…". A prefill naming a
		// missing key selects it; any other non-empty prefill selects
		// "Another key…" with the field filled; empty selects the placeholder.
		key_chooser(Wt::WContainerWidget*           parent,
		            const std::string&              id_prefix,
		            const std::vector<missing_image>& missing,
		            const std::string&              prefill);

		// The chosen key, trimmed; "" when the placeholder is selected, or
		// "Another key…" with an empty field.
		std::string key() const;

		// For the caller's report(): the control to focus and mark invalid
		// (the text field once "Another key…" is chosen, else the select).
		Wt::WFormWidget* focus_target() const;

		// The error element belonging to focus_target().
		form_field focus_field() const;

		// Clears the error on both controls (the one flagged may no longer be
		// the focus target if the person changed the select since).
		void clear_errors() const;

	private:
		bool another_chosen() const;

		std::vector<std::string> m_keys; // option i+1's key
		form_field               m_select;
		form_field               m_other;
	};

	// The two refusals both adopt forms (the dashboard's review and the
	// picker's) give before adopting, against their own fields: clears the
	// chooser's and `alt`'s errors, then flags an empty key on the chooser
	// and empty alt text on `alt`. Returns the sentence the form's status
	// says, "" when both are given. adopt_unlisted_file applies the same
	// rules again itself.
	std::string check_adopt_fields(const key_chooser& chooser, const form_field& alt);
} // namespace admin
