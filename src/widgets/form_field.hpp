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

// The element focus moves to when a submission fails, so a screen-reader user
// learns it failed rather than silently re-reading the fields. Starts hidden.
Wt::WText* add_error_summary(Wt::WContainerWidget* parent, const std::string& id);

// Politely announced confirmations.
Wt::WText* add_live_region(Wt::WContainerWidget* parent);

void clear_field_error(const form_field& field);
void set_field_error(const form_field& field, const std::string& message);
