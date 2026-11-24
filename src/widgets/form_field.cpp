#include "form_field.hpp"

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLabel.h>
#include <Wt/WPasswordEdit.h>
#include <Wt/WPushButton.h>

#include "widgets/icons.hpp"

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
	// Wt otherwise inlines white-space:nowrap on the label, and a long one
	// runs out of its form (the attachment review's removal reason did, by
	// about 400px, in both themes).
	label->setWordWrap(true);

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

namespace
{
	// Holds the Show/Hide password button, and builds it only once JavaScript
	// is running.
	//
	// Without JavaScript, Wt renders any <button> with a server-side click
	// handler as type="submit" (DomElement.C, the needButtonWrap path) so the
	// click can reach the server at all. Placed after the input, the toggle
	// would then be the first submit button in the form, and so its DEFAULT
	// button: Enter in either field would toggle the password instead of
	// signing in, and pressing it would first trip the browser's required-
	// field validation. The no-JavaScript sign-in path is one this site
	// deliberately supports (members.spec.ts), so there the form stays
	// exactly as it was, with no toggle.
	//
	// Progressive bootstrap means even a scripted visitor's first response is
	// plain HTML. enableAjax() is Wt's notification that the page has been
	// upgraded; it recurses through every widget, so the toggle appears then.
	class password_toggle_slot: public Wt::WContainerWidget
	{
	public:
		password_toggle_slot(Wt::WPasswordEdit* edit, std::string field_id)
		: m_edit{edit},
		  m_field_id{std::move(field_id)}
		{
			setStyleClass("password-toggle-slot");
			if(Wt::WApplication::instance()->environment().ajax())
			{
				build();
			}
		}

	protected:
		void enableAjax() override
		{
			Wt::WContainerWidget::enableAjax();
			build();
		}

	private:
		void build()
		{
			if(m_built)
			{
				return;
			}
			m_built = true;

			// An eye inside the field's right edge (_forms.scss). The visible
			// name is gone, so the accessible name and the tooltip carry it.
			auto* const toggle = ui::add_icon_button(this, ui::icon::eye, "Show password");
			toggle->setId(m_field_id + "-toggle");
			toggle->addStyleClass("password-toggle");
			toggle->setAttributeValue("aria-controls", m_field_id);
			toggle->clicked().connect([edit = m_edit, toggle] {
				const bool show = !edit->isTextVisible();
				edit->setTextVisible(show);
				// The label states the action, not the state, so no
				// aria-pressed: a toggle whose name changes AND which reports
				// pressed is announced twice over.
				ui::set_icon_button(toggle,
				                    show ? ui::icon::eye_off : ui::icon::eye,
				                    show ? "Hide password" : "Show password");
			});
		}

		Wt::WPasswordEdit* m_edit;
		std::string        m_field_id;
		bool               m_built{false};
	};
} // namespace

form_field add_password_field(Wt::WContainerWidget* parent,
                              const std::string&    id,
                              const std::string&    label_text,
                              const std::string&    autocomplete,
                              bool                  required)
{
	auto input = std::make_unique<Wt::WPasswordEdit>();
	input->setRequired(false); // see the header: Wt's validator, not ours
	auto* const edit = input.get();
	edit->addStyleClass("has-toggle"); // right padding for the eye; _forms.scss

	const auto field = add_form_field(parent, id, label_text, std::move(input), required);
	edit->setAttributeValue("autocomplete", autocomplete);

	// Directly after the input, inside the same .field group, so it reads in
	// order: label, field, the control that changes the field, its errors.
	auto* const group = dynamic_cast<Wt::WContainerWidget*>(edit->parent());
	group->insertWidget(group->indexOf(edit) + 1, std::make_unique<password_toggle_slot>(edit, id));

	return field;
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
