#include "contact_form_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <chrono>

#include "form_field.hpp"
#include "widgets/button.hpp"
#include "widgets/section_heading.hpp"

namespace
{
	long long now_ms()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	}
} // namespace

std::unique_ptr<Wt::WWidget> make_contact_form_section(const section_entry&   section,
                                                       contact_db&            store,
                                                       contact::rate_limiter& limiter,
                                                       const std::string&     source_ip)
{
	auto container = std::make_unique<Wt::WContainerWidget>();
	container->setHtmlTagName("section");
	container->setStyleClass("section section-contact");

	// Through the shared rule, as every public section: a blank heading or a
	// NEEDS-INPUT marker is not drawn, and the text is plain.
	ui::add_section_heading(container.get(), section);

	auto* const form = container->addNew<Wt::WContainerWidget>();
	// Deliberately NOT an actual <form> element. Wt's own progressive-bootstrap
	// fallback already wraps the whole page body in one auto-generated
	// <form id="Wt-form"> (used for the non-JS POST-based signal path), so a
	// nested <form> here would be a second, illegally-nested <form> — HTML5
	// forbids form elements inside form elements, and browsers silently drop
	// the inner start tag while parsing. That desyncs the DOM the browser
	// actually builds from the one Wt's ajax bootstrap script assumes it
	// built, and the mismatch crashes window.WtLoadWidgetTree() partway
	// through with "Cannot set properties of null (setting 'onfocus')" —
	// which aborts the rest of that script, including the submit button's
	// click wiring. The class name carries the "form" styling; the element
	// itself must stay a <div>.
	form->setStyleClass("contact-form");

	// Focus lands here when submission fails, so a screen reader user learns
	// the form was not sent rather than silently re-reading the fields.
	auto* const summary = add_error_summary(form, "form-summary");

	const auto name    = add_form_field(form, "contact-name", "Your name", std::make_unique<Wt::WLineEdit>(), true);
	const auto email   = add_form_field(form, "contact-email", "Your email address", std::make_unique<Wt::WLineEdit>(), true);
	const auto subject = add_form_field(form, "contact-subject", "Subject", std::make_unique<Wt::WLineEdit>(), false);
	const auto body    = add_form_field(form, "contact-body", "Message", std::make_unique<Wt::WTextArea>(), true);

	email.control->setAttributeValue("type", "email");
	email.control->setAttributeValue("autocomplete", "email");
	name.control->setAttributeValue("autocomplete", "name");

	// The honeypot is hidden from sight AND from assistive technology, so a
	// screen reader user is never asked to fill in a trap field.
	auto* const honeypot_group = form->addNew<Wt::WContainerWidget>();
	honeypot_group->setStyleClass("honeypot");
	honeypot_group->setAttributeValue("aria-hidden", "true");
	auto* const honeypot = honeypot_group->addNew<Wt::WLineEdit>();
	honeypot->setAttributeValue("tabindex", "-1");
	honeypot->setAttributeValue("autocomplete", "off");

	auto* const submit = ui::add_button(form, "Send message", ui::button_kind::primary);

	// Announced politely on success, so the confirmation is not missed.
	auto* const live = add_live_region(form);

	const auto rendered_at = now_ms();

	submit->clicked().connect(
	  [=, &store, &limiter] {
		  for(const auto* const f: {&name, &email, &subject, &body})
		  {
			  clear_field_error(*f);
		  }
		  summary->hide();
		  live->setText("");

		  contact::submission_input input;
		  input.name                = name.control->valueText().toUTF8();
		  input.email               = email.control->valueText().toUTF8();
		  input.subject             = subject.control->valueText().toUTF8();
		  input.body                = body.control->valueText().toUTF8();
		  input.honeypot            = honeypot->text().toUTF8();
		  input.source_ip           = source_ip;
		  input.form_rendered_at_ms = rendered_at;
		  input.submitted_at_ms     = now_ms();

		  auto reason = contact::validate(input, contact::limits{});

		  if(reason == contact::reject_reason::none && !limiter.allow(source_ip, input.submitted_at_ms))
		  {
			  reason = contact::reject_reason::rate_limited;
		  }

		  if(reason != contact::reject_reason::none)
		  {
			  summary->setText(std::string{contact::message_for(reason)});
			  summary->show();
			  summary->setFocus();

			  // Point at the specific field only for genuine user errors.
			  if(reason == contact::reject_reason::bad_email)
			  {
				  set_field_error(email, "Please enter a valid email address.");
			  }
			  else if(reason == contact::reject_reason::missing_required)
			  {
				  for(const auto* const f: {&name, &email, &body})
				  {
					  if(f->control->valueText().empty())
					  {
						  set_field_error(*f, "This field is required.");
					  }
				  }
			  }
			  return;
		  }

		  contact_submission_entry entry;
		  entry.name        = input.name;
		  entry.email       = input.email;
		  entry.subject     = input.subject;
		  entry.body        = input.body;
		  entry.received_at = Wt::WDateTime::currentDateTime();
		  entry.source_ip   = input.source_ip;

		  store.record(entry);

		  name.control->setValueText("");
		  email.control->setValueText("");
		  subject.control->setValueText("");
		  body.control->setValueText("");

		  live->setText("Thank you. Your message has been received.");
	  });

	return container;
}
