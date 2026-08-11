#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "contact.hpp"

// Submissions are stored here and read by the admin inbox
// (src/admin/inbox_view.cpp). No outbound email: a form that silently fails to
// deliver is worse than one that visibly stores.
class contact_db
{
public:
	explicit contact_db(const std::string& db_path);

	long long                               record(const contact_submission_entry& entry);
	std::optional<contact_submission_entry> find(long long id);
	std::size_t                             submission_count();

	// Newest first. Whole entries rather than a summary row: the site's entire
	// submission history is a few hundred short messages, and a summary type
	// would be a second definition of "a submission" that the detail screen
	// then has to reconcile with this one.
	std::vector<contact_submission_entry> list_submissions(bool unhandled_only);

	// What the dashboard reports. Counted in SQL rather than by measuring
	// list_submissions(), so the dashboard does not load every message body to
	// print one number.
	std::size_t unhandled_count();

	// False when no row has that id — the caller decides whether that is worth
	// a message. Neither throws: both are reachable from a URL a visitor typed.
	bool set_handled(long long id, bool handled);
	bool remove_submission(long long id);

private:
	Wt::Dbo::Session m_dbo;
};
