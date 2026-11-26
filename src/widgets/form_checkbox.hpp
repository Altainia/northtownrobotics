#pragma once

#include <Wt/Http/Request.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WEnvironment.h>

#include <string>
#include <utility>

namespace ui
{
	// Every checkbox in the tree. Never construct a bare Wt::WCheckBox.
	//
	// Without JavaScript, Wt's own checkbox cannot be unticked. A plain HTML
	// form post leaves an unticked box out entirely, and
	// WAbstractToggleButton::setFormData changes state only when values were
	// posted, so a box the server built ticked stays ticked whatever the
	// visitor did. For "Also delete their photo" that deletes a photograph
	// against the visitor's choice; for a Published box it publishes a page
	// the visitor unpublished.
	//
	// With Ajax off, Wt posts the whole page form on every submit (one form
	// wraps the page), so an absent value means unticked, and this says so by
	// handing the base class the "0" Ajax itself would have sent, so its
	// read-only and changed-on-the-server guards still apply. With Ajax on,
	// Wt sends every box's value explicitly and nothing changes.
	//
	// The one plain-mode request that carries no form at all is a GET whose
	// URL names a signal (an anchor with a click handler and no href; see
	// DomElement.C). This would untick every box on such a request. No screen
	// builds one today, and unticking is the safe direction for every box
	// here: each acts only when a submit button is pressed, which posts the
	// form and so restates the visitor's ticks.
	class form_checkbox: public Wt::WCheckBox
	{
	public:
		form_checkbox() = default;
		explicit form_checkbox(const Wt::WString& text): Wt::WCheckBox{text} {}

	protected:
		void setFormData(const FormData& form_data) override
		{
			if(form_data.values.empty() && !Wt::WApplication::instance()->environment().ajax())
			{
				static const Wt::Http::ParameterValues unticked{"0"};
				Wt::WCheckBox::setFormData(FormData{unticked, form_data.files});
				return;
			}
			Wt::WCheckBox::setFormData(form_data);
		}
	};
}
