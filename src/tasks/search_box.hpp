#pragma once

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLineEdit.h>

#include <functional>
#include <string>

namespace tasks
{
	// A task search box: the board's (#board-search) and the Archive's
	// (#archive-search). Without JavaScript, Enter in it submits the page's
	// form through the form's first submit button (the header's mail or bell
	// toggle, never the screen's own Search), so the box tells its screen what
	// every post brings: `posted` gets the posted text as Wt reads it, before
	// the pressed button's handler runs. With scripts it is a plain WLineEdit.
	class search_box: public Wt::WLineEdit
	{
	public:
		using Wt::WLineEdit::WLineEdit;
		std::function<void(const std::string&)> posted;

		void setFormData(const FormData& form_data) override
		{
			Wt::WLineEdit::setFormData(form_data);
			// The posted words themselves: Wt keeps the text the server set
			// when it has not been drawn since, and this compares what was sent.
			if(posted && !form_data.values.empty() && !Wt::WApplication::instance()->environment().ajax())
			{
				posted(form_data.values.front());
			}
		}
	};
} // namespace tasks
