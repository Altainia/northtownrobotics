#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "content/needs_input.hpp"
#include "content/page.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	// A public section's own heading: an h2 (the page title owns the h1),
	// drawn only when it is text a visitor may see — not blank, not a
	// NEEDS-INPUT marker. Returns the heading it drew, or null for none:
	// whether there is one is what child_heading_tag below needs to know, and
	// the heading itself is what a gallery's strip is named by.
	inline Wt::WText* add_section_heading(Wt::WContainerWidget* container, const section_entry& section)
	{
		if(!content::is_shown_text(section.heading))
		{
			return nullptr;
		}
		return add_heading(container, "h2", section.heading);
	}

	// The tag for a heading `depth` levels below the section's own: a tier,
	// an event title, a person's name. With no section heading everything
	// moves up one, so the levels under the page's h1 never skip.
	inline std::string child_heading_tag(bool section_has_heading, int depth = 1)
	{
		return "h" + std::to_string(1 + depth + (section_has_heading ? 1 : 0));
	}
} // namespace ui
