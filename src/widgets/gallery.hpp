#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "content/gallery_display.hpp"
#include "media/image_source.hpp"

// A gallery: an album's photos, as a page's gallery section and a robot's
// page draw them, so the two are one layout.
//
//   Grid:   every photo in one 4:3 frame, cropped to fill (cover), or shown
//           whole on the surface fill (contain) when its recorded shape is
//           wider than 2:1 or taller than 1:2, so a panorama or a phone's
//           tall screenshot is never a sliver.
//   Strip:  one row at a fixed height (20rem, 16rem below 48rem), each photo
//           whole, sliding sideways by scroll snap inside a named, focusable
//           ui::add_scroll_region; Previous and Next only with scripts
//           (resources/js/gallery_strip.js), never autoplay.
//   Automatic: the server marks the count (data-count, and
//           gallery-some for more than 3, gallery-many for more than 6), and
//           the stylesheet chooses by width with no script: a strip above 6
//           photos on a wide screen and above 3 below 48rem, else the grid.
//
// Every <img> whose smaller copy the scan recorded carries a srcset of that
// copy and the original, with sizes worked out from the display and its shape.
namespace ui
{
	struct gallery_photo
	{
		// What make_asset_image drew: an <img>, or a drafter's stand-in.
		std::unique_ptr<Wt::WWidget> image;
		std::string                  caption;
		// The recorded size; 0 is unknown (framed as 4:3).
		int width{0};
		int height{0};
	};

	// The album's photos that draw (make_asset_image's rules: described, and
	// resolving through `images`), each <img> given its srcset. Withheld
	// photos are their stand-ins.
	std::vector<gallery_photo> gallery_photos(image_source& images, const std::string& album,
	                                          content::gallery_display display);

	// Whether a photo of this recorded size is shown whole in a grid's frame
	// (contain) rather than cropped to fill it (cover): wider than 2:1 or
	// taller than 1:2. Unknown is cover.
	bool shown_whole_in_grid(int width, int height);

	// The photos as the gallery `display` lays them out, into `parent`. The
	// strip's region is named by the element `labelled_by` names (the
	// section's heading, else the page's title), and `name` ("2024") is what
	// Previous and Next say they move through. `id_prefix` makes the ids
	// (`<id_prefix>-track`). Draws nothing for no photos. Returns the strip's
	// region, or null when the gallery never scrolls (or has no photos).
	Wt::WContainerWidget* add_gallery(Wt::WContainerWidget* parent, std::vector<gallery_photo> photos,
	                                  content::gallery_display display, std::string_view id_prefix,
	                                  std::string_view labelled_by, std::string_view name);
} // namespace ui
