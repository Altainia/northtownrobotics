#include "name_form.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLineEdit.h>

#include <memory>
#include <stdexcept>
#include <utility>

#include "auth/display_name_rules.hpp"
#include "widgets/button.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	form_field add_name_field(Wt::WContainerWidget* parent, const std::string& id_prefix, const std::string& current)
	{
		const auto field_id = id_prefix + "-field";
		auto       edit     = std::make_unique<Wt::WLineEdit>(Wt::WString::fromUTF8(current));
		// A name is not a credential or an address the browser should offer.
		edit->setAttributeValue("autocomplete", "off");
		edit->setAttributeValue("spellcheck", "false");
		auto field = add_form_field(parent, field_id, std::string{name_field_label}, std::move(edit), false);
		field.control->setAttributeValue("aria-describedby", id_prefix + "-hint " + field_id + "-error");

		// The rules' hint (.field-help, as change password's guidance is)
		// between the label and the control, so it is read after the name of
		// the field it is about and before the field.
		auto* const group = dynamic_cast<Wt::WContainerWidget*>(field.control->parent());
		if(group == nullptr)
		{
			throw std::logic_error("add_name_field: the field's control is not in a container");
		}
		auto* const help = add_paragraph(group, name_field_hint, "field-help");
		help->setId(id_prefix + "-hint");
		auto owned = group->removeWidget(help);
		group->insertWidget(group->indexOf(field.control), std::move(owned));
		return field;
	}

	std::string name_changed_since_message(const std::string& stored)
	{
		return "This name was changed to " + stored + " since you opened the form.";
	}

	name_form::name_form(name_form_options options):
	  m_options{std::move(options)},
	  m_drawn{auth::normalize_display_name(m_options.current)},
	  m_form_id{m_options.id + "-form"}
	{
		setStyleClass("name-form");
		// Not a <form> element: Wt's progressive-bootstrap fallback already
		// wraps the page body in one (see contact_form_section.cpp).
		track_dirty(this, m_form_id);
		m_status.attach(this, m_options.id + "-summary");

		m_field             = add_name_field(this, m_options.id, m_options.current);
		const auto field_id = m_options.id + "-field";

		auto* const actions = add_form_actions(this);

		switch(m_options.cancel)
		{
		case name_form_cancel::close_dialog:
		{
			// A close request, as the dialog's own Close is: with a name typed
			// it asks "Discard what you've entered?" first (dialog.js).
			auto* const cancel = add_button(actions, "Cancel", button_kind::secondary, m_options.id + "-cancel");
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
			break;
		}
		case name_form_cancel::link:
		{
			auto* const back = actions->addNew<Wt::WAnchor>(page_link(m_options.cancel_path));
			set_plain_text(back, "Cancel");
			back->setId(m_options.id + "-cancel");
			style_as_button(back, button_kind::secondary);
			break;
		}
		}

		// The act last (ui::add_form_actions).
		m_save = add_button(actions, "Save", button_kind::primary, m_options.id + "-save");
		// Without JavaScript the press is a native submit of the page-wide Wt
		// form; nothing here is `required`, but this keeps the browser out of
		// it should that change: the server answers every refusal.
		m_save->setAttributeValue("formnovalidate", "formnovalidate");
		follow_dirty(m_save, m_form_id, "Save", field_id);
		m_save->clicked().connect(this, &name_form::submit);

		m_field.control->enterPressed().connect(this, &name_form::submit);
	}

	void name_form::submit()
	{
		if(m_options.signed_in && !m_options.signed_in())
		{
			return;
		}

		clear_field_error(m_field);
		m_status.clear();

		const auto typed      = m_field.control->valueText().toUTF8();
		const auto normalized = auth::normalize_display_name(typed);
		const auto stored_now = m_options.stored ? m_options.stored() : std::optional<std::string>{m_drawn};
		if(stored_now.has_value() && normalized == auth::normalize_display_name(*stored_now))
		{
			m_drawn = normalized;
			mark_clean(m_form_id);
			m_status.announce(name_unchanged_message);
			return;
		}
		if(stored_now.has_value() && normalized == m_drawn)
		{
			// The drawn name is not a choice (without JavaScript Save is
			// always enabled, pressed on an untouched field too), and
			// sending it would put back what someone else saved since. The
			// stored name is drawn instead, and the form marked clean (the
			// field holds exactly what is stored, so nothing is lost by
			// leaving). form_dirty.js takes its baseline at the next touch,
			// so the drawn name typed again is a change, and Save saves it.
			m_drawn = auth::normalize_display_name(*stored_now);
			if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(m_field.control))
			{
				edit->setText(Wt::WString::fromUTF8(*stored_now));
			}
			mark_clean(m_form_id);
			m_status.report(name_changed_since_message(*stored_now));
			return;
		}
		const auto result = m_options.submit(typed);
		if(!result)
		{
			set_field_error(m_field, result.error());
			m_status.report(result.error());
			// Last: a receiver may close the popup holding this form.
			m_refused.emit(result.error());
			return;
		}

		// What the host stored, so the field and every host show the name as
		// it now is.
		const auto& stored = *result;
		m_drawn            = auth::normalize_display_name(stored);
		if(auto* const edit = dynamic_cast<Wt::WLineEdit*>(m_field.control))
		{
			edit->setText(Wt::WString::fromUTF8(stored));
		}
		mark_saved(m_save, m_form_id);
		// Last: a receiver may close the popup holding this form.
		m_saved.emit(stored);
	}
} // namespace ui
