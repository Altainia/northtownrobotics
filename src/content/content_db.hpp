#pragma once

#include <Wt/Dbo/Session.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include "page.hpp"

class content_db
{
public:
	explicit content_db(const std::string& db_path);

	long long add_page(const page_entry& e);
	long long add_section(const section_entry& e);

	std::vector<page_entry>    load_pages(bool published_only);
	std::optional<page_entry>  find_page(const std::string& slug);
	std::vector<section_entry> load_sections(long long page_id);
	std::size_t                page_count();

	// Exposed so sibling wrappers in the same process can share the connection
	// during seeding; not used by page controllers.
	Wt::Dbo::Session& session() { return m_dbo; }

private:
	Wt::Dbo::Session m_dbo;
};
