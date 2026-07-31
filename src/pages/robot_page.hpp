#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "content/robot.hpp"
#include "media/media_db.hpp"

namespace robots
{
	// Map a retired GoDaddy path segment to its modern slug, or "" if there is
	// no mapping. The old URLs are indexed, so they redirect rather than 404.
	std::string legacy_redirect(const std::string& legacy_slug);
} // namespace robots

// One template for all 11 robots. Adding the 2026 robot is a fixture entry.
class robot_page: public Wt::WContainerWidget
{
public:
	robot_page(const robot_entry& robot, media_db& media);
};
