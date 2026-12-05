#include "contact_in_use.hpp"

#include <algorithm>

#include "contact/contact_db.hpp"
#include "content/content_db.hpp"

namespace contact
{
	bool contact_in_use(content_db& content, contact_db& contact)
	{
		// A message is the cheaper question, and settles it alone.
		if(contact.submission_count() > 0)
		{
			return true;
		}
		// load_pages(true) reads only the live table's published rows: a
		// draft's sections are in content_draft, never here, so a contact form
		// added in a draft and not yet published does not count.
		for(const auto& page: content.load_pages(true))
		{
			const auto sections = content.load_sections(page.id);
			if(std::ranges::any_of(sections, [](const auto& s) { return s.type == "contact_form"; }))
			{
				return true;
			}
		}
		return false;
	}
} // namespace contact
