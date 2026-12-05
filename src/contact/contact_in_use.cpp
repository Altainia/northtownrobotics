#include "contact_in_use.hpp"

#include "contact/contact_db.hpp"
#include "content/content_db.hpp"

namespace contact
{
	bool contact_in_use(content_db& content, contact_db& contact)
	{
		// Two counts in SQL, the cheaper first: a message settles it alone.
		// The page count reads only the live tables' published rows: a
		// draft's sections are in content_draft, never here, so a contact form
		// added in a draft and not yet published does not count.
		return contact.submission_count() > 0 || content.published_section_count("contact_form") > 0;
	}
} // namespace contact
