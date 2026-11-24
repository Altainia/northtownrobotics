#pragma once

#include <Wt/WContainerWidget.h>

#include <string>
#include <utility>
#include <vector>

#include "content/robot.hpp"
#include "media/media_db.hpp"

namespace robots
{
	// Map a retired GoDaddy path segment to its modern slug, or "" if there is
	// no mapping.
	std::string legacy_redirect(const std::string& legacy_slug);

	// The whole table, so main() can mount a 301 at each retired path. Pairs are
	// (retired path segment, modern slug).
	const std::vector<std::pair<std::string, std::string>>& legacy_redirects();
} // namespace robots

// One template for all 11 robots. Adding the 2026 robot is a fixture entry.
class robot_page: public Wt::WContainerWidget
{
public:
	robot_page(const robot_entry& robot, media_db& media, const std::string& site_url);
};
