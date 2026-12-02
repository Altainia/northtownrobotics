#pragma once

#include <Wt/WContainerWidget.h>

#include <string>
#include <utility>
#include <vector>

#include "content/robot.hpp"
#include "media/image_source.hpp"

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
// Its images come through `images`: live_images for a visitor, a draft's
// overlay for a preview (the hero as the "robot-hero" placement, the gallery
// as the album named by the slug), so a preview is this page's own code.
class robot_page: public Wt::WContainerWidget
{
public:
	robot_page(const robot_entry& robot, image_source& images, const std::string& site_url);
};
