#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <optional>
#include <string>

#include "contact.hpp"

// Submissions are readable only through the database until sub-project 2 adds
// an authenticated admin view. No outbound email in this sub-project.
class contact_db
{
public:
	explicit contact_db(const std::string& db_path);

	long long                               record(const contact_submission_entry& entry);
	std::optional<contact_submission_entry> find(long long id);
	std::size_t                             submission_count();

private:
	Wt::Dbo::Session m_dbo;
};
