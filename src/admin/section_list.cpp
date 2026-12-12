#include "admin/section_list.hpp"

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>

#include "content/section_types.hpp"
#include "text.hpp"

namespace admin
{
	std::string section_type_label(const std::string& type)
	{
		const auto* const info = content::find_section_type(type);
		return info != nullptr ? std::string{info->label} : std::string{"Unrecognized section"};
	}

	std::string section_summary(const section_entry& s)
	{
		const auto heading = text::trim_copy(s.heading);
		return heading.empty() ? section_type_label(s.type) + " (no heading)" : heading;
	}

	std::string section_summary_suffix(const section_entry& s, std::size_t position, std::size_t count)
	{
		return ", " + section_type_label(s.type) + ", section " + std::to_string(position) + " of " +
		       std::to_string(count);
	}

	section_list_bridge::section_list_bridge()
	{
		setId("section-list-bridge");
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_functions();
		}
	}

	void section_list_bridge::define_functions()
	{
		Wt::WApplication::instance()->doJavaScript(
		  "window.ntrSectionDrop=function(f,t,b){" + m_drop.createCall({"f", "t", "b"}) +
		  "};window.ntrSectionToggle=function(i,o){" + m_toggle.createCall({"i", "o"}) + "};" +
		  // Every section's open and close, reported so a rebuild draws the
		  // same ones open: one listener for the document, in the capture
		  // phase (toggle does not bubble), added once however often this
		  // runs. A section's <details> is its wrapper's only child.
		  "if(!window.ntrSectionToggleBound){window.ntrSectionToggleBound=true;"
		  "document.addEventListener('toggle',function(e){var d=e.target,w=d&&d.parentElement;"
		  "if(d instanceof HTMLDetailsElement&&w&&w.hasAttribute('data-section-index')&&"
		  "window.ntrSectionToggle){window.ntrSectionToggle(w.id,d.open?1:0);}},true);}");
	}

	void section_list_bridge::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_functions();
	}
	std::string section_move_focus(std::string_view which, std::size_t to, std::size_t count)
	{
		const auto last = count == 0 ? 0 : count - 1;
		if((which == "first" || which == "earlier") && to == 0)
		{
			return "later";
		}
		if((which == "later" || which == "last") && to >= last)
		{
			return "earlier";
		}
		return std::string{which};
	}
} // namespace admin
