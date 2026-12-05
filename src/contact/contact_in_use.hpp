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
	// A published page whose title or nav label is a NEEDS-INPUT marker does
	// not count: a visitor gets the ordinary 404 for the first
	// (content::is_for_visitors) and finds no link to the second.
	bool contact_in_use(content_db& content, contact_db& contact);
} // namespace contact
