#include "contact_in_use.hpp"

#include <algorithm>

#include "contact/contact_db.hpp"
#include "content/content_db.hpp"
#include "content/needs_input.hpp"

namespace contact
{
	bool contact_in_use(content_db& content, contact_db& contact)
	{
		// The cheaper first: a message settles it alone. Then one query for
		// the few published pages holding a contact form, with their titles,
		// tested here. Only the live tables are read: a draft's sections are
		// in content_draft, never here, so a contact form added in a draft
		// and not yet published does not count.
		if(contact.submission_count() > 0)
		{
			return true;
		}
		// A page a visitor can reach and find: its title is not a NEEDS-INPUT
		// marker (otherwise the ordinary 404, content::is_for_visitors), and
		// neither is its nav label (otherwise nav::build leaves it out).
		return std::ranges::any_of(content.published_pages_with_section("contact_form"), [](const page_entry& page) {
			return content::is_for_visitors(page) && !content::is_needs_input(page.nav_label);
		});
	}
} // namespace contact
