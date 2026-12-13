#include "widgets/form_switch.hpp"

#include <Wt/WLabel.h>

#include "widgets/ui_text.hpp"

namespace ui
{
	form_switch::form_switch()
	{
		setAttributeValue("role", "switch");
		addStyleClass("form-switch");
	}

	form_switch* add_switch(Wt::WContainerWidget* parent, const std::string& id, const std::string& label, bool on)
	{
		auto* const row = parent->addNew<Wt::WContainerWidget>();
		row->addStyleClass("switch-row");
		auto* const sw = row->addNew<form_switch>();
		sw->setId(id);
		sw->setChecked(on);
		auto* const name = row->addNew<Wt::WLabel>();
		set_plain_text(name, label);
		name->setWordWrap(true); // Wt otherwise inlines white-space:nowrap
		name->setBuddy(sw);
		return sw;
	}
}
