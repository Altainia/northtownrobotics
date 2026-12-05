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
	// that: a count of the messages in SQL, then one query for the published
	// pages holding a contact_form section (their titles only, no section
	// body read).
	//
	// A published page counts exactly when content::is_for_visitors holds: one
	// titled with a NEEDS-INPUT marker is the ordinary 404 to a visitor and
	// does not count. Only the title is asked: a marker nav label keeps the
	// page out of the nav, but it is still reachable by its address.
	bool contact_in_use(content_db& content, contact_db& contact);
} // namespace contact
