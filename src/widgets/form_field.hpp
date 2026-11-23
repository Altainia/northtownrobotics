#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFormWidget.h>
#include <Wt/WText.h>

#include <memory>
#include <string>

// A labelled control plus the element its errors go in.
//
// Extracted from contact_form_section so the sign-in, claim and account forms
// share one implementation of the accessibility wiring rather than four
// near-copies. The rules it encodes are the ones that break silently: a real
// <label> bound with setBuddy() rather than a placeholder standing in for one,
// errors in an element the control names through aria-describedby, and never a
// colour-only signal.
struct form_field
{
	Wt::WFormWidget* control{nullptr};
	Wt::WText*       error{nullptr};
};

form_field add_form_field(Wt::WContainerWidget*            parent,
                          const std::string&               id,
                          const std::string&               label_text,
                          std::unique_ptr<Wt::WFormWidget> control,
                          bool                             required);

// A password field: add_form_field's wiring, a WPasswordEdit, and a real
// "Show password" button that toggles it.
//
// WPasswordEdit, because Wt 4.13 deprecates WLineEdit::setEchoMode. Two of
// its defaults are deliberately not used:
//
// - Its WPasswordValidator is MANDATORY by default, which attaches Wt's own
//   client-side validation (a "This field cannot be empty" title tooltip and
//   Wt's invalid styling) beside this project's error summary and per-field
//   error element. That is turned off; required-ness stays where every other
//   field keeps it, in `required`.
//
// - Its built-in reveal button (setRevealButtonEnabled, Wt 4.15) is NOT
//   used. Wt documents it as "can only be activated with a pointer device":
//   it is a background image inside the input, with no keyboard access and
//   nothing for a screen reader to announce. Wt's own advice is to connect
//   your own control to setTextVisible(), which is what the toggle here is —
//   a <button type="button"> after the input, its label saying what pressing
//   it will do, and aria-controls naming the field. It renders only once
//   JavaScript is running: without it, Wt would make it a submit button and
//   the form's default one (see password_toggle_slot in form_field.cpp).
//
// `autocomplete` is "current-password" or "new-password", so a password
// manager offers or saves the right credential.
form_field add_password_field(Wt::WContainerWidget* parent,
                              const std::string&    id,
                              const std::string&    label_text,
                              const std::string&    autocomplete,
                              bool                  required);

// Both helpers below return a WText already set to TextFormat::Plain. That is
// a safety default, not a formatting preference: WText sanitises inside
// setText(), against whatever format is current at that instant, so
// setText()-then-setTextFormat(Plain) escapes nothing at all. This branch
// shipped that exact ordering four times. A caller that wants markup in these
// elements has to ask for it explicitly.

// The element focus moves to when a submission fails, so a screen-reader user
// learns it failed rather than silently re-reading the fields. Starts hidden.
Wt::WText* add_error_summary(Wt::WContainerWidget* parent, const std::string& id);

// Politely announced confirmations.
Wt::WText* add_live_region(Wt::WContainerWidget* parent);

void clear_field_error(const form_field& field);
void set_field_error(const form_field& field, const std::string& message);
