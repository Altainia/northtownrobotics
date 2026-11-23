#include "form_field.hpp"

#include <Wt/WLabel.h>

form_field add_form_field(Wt::WContainerWidget*            parent,
                          const std::string&               id,
                          const std::string&               label_text,
                          std::unique_ptr<Wt::WFormWidget> control,
                          bool                             required)
{
	auto* const group = parent->addNew<Wt::WContainerWidget>();
	group->setStyleClass("field");

	// WLabel is not a container (it derives from WInteractWidget, not
	// WContainerWidget), so the "(required)" marker cannot be a child widget.
	// It is embedded in the label's own text instead, relying on WLabel's
	// default XHTML text format; label_text is always a caller's hard-coded
	// string, never user input, so that is safe.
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

	return form_field{widget, error};
}

std::unique_ptr<Wt::WPasswordEdit> make_password_input()
{
	auto input = std::make_unique<Wt::WPasswordEdit>();
	input->setRequired(false);
	return input;
}

Wt::WText* add_error_summary(Wt::WContainerWidget* parent, const std::string& id)
{
	auto* const summary = parent->addNew<Wt::WText>("");
	summary->setId(id);
	// Plain by default, set here so no caller has to remember. This branch
	// shipped the same ordering bug four times and swept for it twice: WText
	// sanitises in setText(), against whatever format is current at that
	// moment, so setText() before setTextFormat(Plain) escapes nothing and
	// the later format change comes too late. Every caller today passes a
	// fixed string, so there is no live bug — this closes the class rather
	// than its instances. A caller that genuinely wants markup here must now
	// say so, which is the direction the default should push.
	summary->setTextFormat(Wt::TextFormat::Plain);
	summary->setInline(false);
	summary->setStyleClass("form-summary");
	// tabindex=-1 makes it programmatically focusable without putting it in
	// the tab order; role=alert makes the text announced when it appears.
	summary->setAttributeValue("tabindex", "-1");
	summary->setAttributeValue("role", "alert");
	summary->hide();
	return summary;
}

Wt::WText* add_live_region(Wt::WContainerWidget* parent)
{
	auto* const live = parent->addNew<Wt::WText>("");
	// Plain by default, for the same reason as add_error_summary above.
	live->setTextFormat(Wt::TextFormat::Plain);
	live->setInline(false);
	live->setStyleClass("form-success");
	live->setAttributeValue("role", "status");
	live->setAttributeValue("aria-live", "polite");
	return live;
}

void clear_field_error(const form_field& field)
{
	field.error->setText("");
	field.control->removeStyleClass("has-error");
	field.control->setAttributeValue("aria-invalid", "");
}

void set_field_error(const form_field& field, const std::string& message)
{
	// Text, a style class AND aria-invalid: the style class alone would be a
	// colour-only signal, which is exactly what WCAG 1.4.1 forbids.
	field.error->setText(message);
	field.control->addStyleClass("has-error");
	field.control->setAttributeValue("aria-invalid", "true");
}
