#pragma once

#include <Wt/WDateTime.h>

#include <optional>
#include <string>
#include <vector>

#include "display/date_format.hpp"
#include "contact/contact.hpp"
#include "mail/message.hpp"

namespace mail
{
	// Submissions strictly after `watermark`, or all of them when there is no
	// watermark yet.
	//
	// Filters a list the caller already has rather than adding a query to
	// contact_db: that class's own header records that the site's entire
	// submission history is "a few hundred short messages", so a second query
	// would be surface added for nothing.
	std::vector<contact_submission_entry> submissions_since(const std::vector<contact_submission_entry>& all,
	                                                        const std::optional<Wt::WDateTime>& watermark);

	// nullopt when there is nothing to report. A digest that arrives every
	// morning saying "nothing happened" is the fastest way to teach someone to
	// filter this sender to trash.
	//
	// Carries counts, names and a link — never a submission's body or address.
	// A stored submission is person-identifying data the team chose to keep in
	// one place, and mail spreads it to every inbox that address forwards to.
	//
	// `display_zone` is an IANA zone name: each entry's received_at (stored
	// UTC) is converted through mail::to_local before it is printed, so a
	// Chicago team reads Chicago times rather than UTC.
	std::optional<message> compose_contact_digest(const std::vector<contact_submission_entry>& since,
	                                              const std::string&                          to,
	                                              const std::string&                          site_url,
	                                              const std::string&                          display_zone,
	                                              const display::date_format&                 formats = {});
} // namespace mail
