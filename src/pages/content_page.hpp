#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/content_db.hpp"
#include "media/media_db.hpp"

// Renders one page: its <h1>, then its sections in order. Every page in the
// site except the robot detail pages and the 404 goes through this class.
class content_page: public Wt::WContainerWidget
{
public:
	content_page(const page_entry&      page,
	             content_db&            content,
	             media_db&              media,
	             contact_db&            contact_store,
	             contact::rate_limiter& limiter,
	             const std::string&     source_ip);
};
