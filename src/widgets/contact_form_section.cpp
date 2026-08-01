#include "contact_form_section.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WDateTime.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <chrono>

namespace
{
	long long now_ms()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
	}

	// A label bound to its control, plus a description element the control
	// points at with aria-describedby. Errors go in the description, never in
	// the placeholder and never signalled by color alone.
	struct field
	{
		Wt::WFormWidget* control{nullptr};
		Wt::WText*       error{nullptr};
	};

	field add_field(Wt::WContainerWidget*            parent,
	                const std::string&               id,
	                const std::string&               label_text,
	                std::unique_ptr<Wt::WFormWidget> control,
	                bool                             required)
	{
		auto* const group = parent->addNew<Wt::WContainerWidget>();
		group->setStyleClass("field");

		// WLabel is not a container (it derives from WInteractWidget, not
		// WContainerWidget), so the "(required)" marker cannot be a child
		// widget. It is embedded in the label's own text instead, relying on
		// WLabel's default XHTML text format; label_text is always one of this
		// file's own hard-coded strings, never user input, so that is safe.
		auto* const label = group->addNew<Wt::WLabel>(label_text);

		auto* const widget = group->addWidget(std::move(control));
		widget->setId(id);
		label->setBuddy(widget);

		if(required)
		{
			widget->setAttributeValue("required", "required");
			label->setText(Wt::WString::fromUTF8(label_text + " <span class=\"field-required\">(required)</span>"));
		}

		auto* const error = group->addNew<Wt::WText>("");
		error->setId(id + "-error");
		error->setInline(false);
		error->setStyleClass("field-error");
		widget->setAttributeValue("aria-describedby", id + "-error");

		return field{widget, error};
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

	if(!section.heading.empty())
	{
		auto* const heading = container->addNew<Wt::WText>(section.heading);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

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
	auto* const summary = form->addNew<Wt::WText>("");
	summary->setId("form-summary");
	summary->setInline(false);
	summary->setStyleClass("form-summary");
	summary->setAttributeValue("tabindex", "-1");
	summary->setAttributeValue("role", "alert");
	summary->hide();

	const auto name    = add_field(form, "contact-name", "Your name", std::make_unique<Wt::WLineEdit>(), true);
	const auto email   = add_field(form, "contact-email", "Your email address", std::make_unique<Wt::WLineEdit>(), true);
	const auto subject = add_field(form, "contact-subject", "Subject", std::make_unique<Wt::WLineEdit>(), false);
	const auto body    = add_field(form, "contact-body", "Message", std::make_unique<Wt::WTextArea>(), true);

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

	auto* const submit = form->addNew<Wt::WPushButton>("Send message");
	submit->setStyleClass("button button-primary");

	// Announced politely on success, so the confirmation is not missed.
	auto* const live = form->addNew<Wt::WText>("");
	live->setInline(false);
	live->setStyleClass("form-success");
	live->setAttributeValue("role", "status");
	live->setAttributeValue("aria-live", "polite");

	const auto rendered_at = now_ms();

	submit->clicked().connect(
	  [=, &store, &limiter] {
		  for(const auto* const f: {&name, &email, &subject, &body})
		  {
			  f->error->setText("");
			  f->control->removeStyleClass("has-error");
			  f->control->setAttributeValue("aria-invalid", "");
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
				  email.error->setText("Please enter a valid email address.");
				  email.control->addStyleClass("has-error");
				  email.control->setAttributeValue("aria-invalid", "true");
			  }
			  else if(reason == contact::reject_reason::missing_required)
			  {
				  for(const auto* const f: {&name, &email, &body})
				  {
					  if(f->control->valueText().empty())
					  {
						  f->error->setText("This field is required.");
						  f->control->addStyleClass("has-error");
						  f->control->setAttributeValue("aria-invalid", "true");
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
