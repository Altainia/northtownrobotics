#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "widgets/form_checkbox.hpp"

namespace ui
{
	// A form_checkbox drawn and announced as a switch: role="switch", the class
	// form-switch (_switch.scss draws the track and the knob, a check mark when
	// on and a cross when off, so state is never colour alone). It is a
	// form_checkbox underneath, so without JavaScript a switch left out of a
	// post reads off. Every switch is built through add_switch or constructed
	// as this class; never a bare Wt::WCheckBox, and a plain form_checkbox
	// only where tests/js/test_switch_system.mjs lists it.
	class form_switch: public form_checkbox
	{
	public:
		form_switch();
	};

	// Appends div.switch-row holding the switch (id `id`) and a <label for=id>
	// with `label` as plain text, and returns the switch.
	form_switch* add_switch(Wt::WContainerWidget* parent, const std::string& id, const std::string& label, bool on);
}
