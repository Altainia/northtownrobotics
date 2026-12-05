#pragma once

class content_db;
class contact_db;

namespace contact
{
	// Whether contact is set up: a page live on the site (published, not a
	// draft) holds a contact_form section, or at least one message exists,
	// handled or not, read or not. The mail icon beside the bell is shown only
	// while this is true, and the inbox explains itself while it is false.
	//
	// Asked fresh on every page view and header refresh, never cached, so
	// publishing a contact page shows the icon at the next view and
	// unpublishing it with no messages takes the icon away. Cheap enough for
	// that: two counts in SQL, the messages and then the contact_form
	// sections on published pages, with no section body read.
	//
	// "Published" is the page's own flag and nothing more. A published page
	// whose title is a NEEDS-INPUT marker still counts, though a visitor gets
	// the ordinary 404 for it (content::is_for_visitors), so the mail icon
	// shows and the inbox does not explain itself while no visitor can reach
	// the form (docs/known-issues.md).
	bool contact_in_use(content_db& content, contact_db& contact);
} // namespace contact
