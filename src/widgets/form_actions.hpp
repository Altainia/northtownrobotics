#pragma once

#include <Wt/WContainerWidget.h>

#include <string>
#include <string_view>

// Where a form's buttons go (spec 2026-12-17-forms-polish-design.md, §1): one
// row at the form's end, aligned right, Cancel or Back (secondary) first and
// the act (primary) last; a question's row the same, its safe answer first. A
// destructive button that is not a question's answer (People's Delete…, the
// album photo's Remove from album) sits at the row's far left, in its `start`
// slot, apart from the rest. The links offered after a result ("Create another
// account", "Manage this account") are a row aligned left instead.
//
// Before this, forms placed their buttons nine ways under a dozen identical
// wrapper rules. The look is _form_actions.scss's .form-actions; a caller may
// add its own id or hook class for a test or a layout rule, never a second
// flex row. tests/js/test_form_actions.mjs (ctest form_actions) fails the
// build on a primary button added to a row before a secondary one.
namespace ui
{
	enum class actions_align
	{
		end,  // a form's or a question's actions: right
		start // what-next links after a result: left
	};

	// The row, added to `parent`. `style`, when given, is added after
	// form-actions (an id-less hook a test or a layout rule needs).
	inline Wt::WContainerWidget* add_form_actions(Wt::WContainerWidget* parent, std::string_view style = {},
	                                              actions_align align = actions_align::end)
	{
		auto* const row = parent->addNew<Wt::WContainerWidget>();
		std::string classes{align == actions_align::end ? "form-actions" : "form-actions form-actions-next"};
		if(!style.empty())
		{
			classes += ' ';
			classes += style;
		}
		row->setStyleClass(classes);
		return row;
	}

	// The row's far-left slot, made the first time it is asked for (and
	// always the row's first child, whatever was added before).
	inline Wt::WContainerWidget* form_actions_start(Wt::WContainerWidget* row)
	{
		if(row->count() > 0)
		{
			if(auto* const first = dynamic_cast<Wt::WContainerWidget*>(row->widget(0));
			   first != nullptr && first->hasStyleClass("form-actions-start"))
			{
				return first;
			}
		}
		auto* const slot = row->insertNew<Wt::WContainerWidget>(0);
		slot->setStyleClass("form-actions-start");
		return slot;
	}
} // namespace ui
