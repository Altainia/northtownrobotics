#include "widgets/gallery.hpp"

#include <Wt/WImage.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <cstdio>
#include <string>
#include <tuple>
#include <utility>

#include "content/needs_input.hpp"
#include "widgets/asset_image.hpp"
#include "widgets/icons.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	namespace
	{
		// The shapes past which a grid's 4:3 frame shows a photo whole.
		constexpr double widest_cropped  = 2.0;
		constexpr double tallest_cropped = 0.5;
		// The widest a strip draws a photo, in heights (_sections.scss's
		// $strip-widest).
		constexpr double strip_widest = 2.5;
		// A photo of unknown size is framed as the frame's own shape.
		constexpr double frame_ratio = 4.0 / 3.0;

		// How many photos Automatic turns into a strip at: more than these.
		constexpr std::size_t strip_on_a_phone_above = 3;
		constexpr std::size_t strip_when_wide_above  = 6;

		double ratio_of(int width, int height)
		{
			return width > 0 && height > 0 ? static_cast<double>(width) / height : frame_ratio;
		}

		// A number for CSS or a sizes attribute: up to four decimals, no
		// trailing zeros ("4", "0.45", "1.3333").
		std::string number(double value)
		{
			char buffer[32];
			std::snprintf(buffer, sizeof buffer, "%.4f", value);
			std::string out{buffer};
			out.erase(out.find_last_not_of('0') + 1);
			if(!out.empty() && out.back() == '.')
			{
				out.pop_back();
			}
			return out;
		}

		// The width the photo is drawn at, in rem, on a wide screen (48rem
		// and up) and on a phone, so the browser picks the copy when it is
		// enough. A grid's cell is about 22rem wide (24rem on a phone); a
		// photo cropped to fill its 4:3 frame is drawn wider than the cell
		// when it is wider than the frame. A strip's photo is its height
		// times its shape, never wider than the strip (about 67rem, 24rem) nor
		// than strip_widest heights (_sections.scss's $strip-widest).
		std::string sizes_for(int width, int height, content::gallery_display display)
		{
			const auto   ratio        = ratio_of(width, height);
			const auto   cover        = !shown_whole_in_grid(width, height) ? std::max(1.0, ratio / frame_ratio) : 1.0;
			const double grid_wide    = 22.0 * cover;
			const double grid_narrow  = 24.0 * cover;
			const double strip_wide   = std::min({20.0 * ratio, 67.0, 20.0 * strip_widest});
			const double strip_narrow = std::min({16.0 * ratio, 24.0, 16.0 * strip_widest});
			double       wide         = grid_wide;
			double       narrow       = grid_narrow;
			if(display == content::gallery_display::strip)
			{
				wide   = strip_wide;
				narrow = strip_narrow;
			}
			else if(display == content::gallery_display::automatic)
			{
				wide   = std::max(grid_wide, strip_wide);
				narrow = std::max(grid_narrow, strip_narrow);
			}
			return "(min-width: 48rem) " + number(wide) + "rem, " + number(narrow) + "rem";
		}

		std::string_view display_class(content::gallery_display display, std::size_t count)
		{
			if(display != content::gallery_display::automatic)
			{
				return {};
			}
			if(count > strip_when_wide_above)
			{
				return "gallery-many";
			}
			if(count > strip_on_a_phone_above)
			{
				return "gallery-some";
			}
			return {};
		}

		// Whether this gallery is ever a strip, at any width.
		bool may_scroll(content::gallery_display display, std::size_t count)
		{
			return display == content::gallery_display::strip ||
			       (display == content::gallery_display::automatic && count > strip_on_a_phone_above);
		}
	} // namespace

	bool shown_whole_in_grid(int width, int height)
	{
		if(width <= 0 || height <= 0)
		{
			return false;
		}
		const auto ratio = ratio_of(width, height);
		return ratio > widest_cropped || ratio < tallest_cropped;
	}

	std::vector<gallery_photo> gallery_photos(image_source& images, const std::string& album,
	                                          content::gallery_display display)
	{
		std::vector<gallery_photo> photos;
		for(const auto& item: images.load_album(album))
		{
			auto drawn = draw_asset_image(images, item.asset_key, item.words);
			if(!drawn.widget)
			{
				continue;
			}
			if(auto* const img = dynamic_cast<Wt::WImage*>(drawn.widget.get());
			   img != nullptr && !drawn.image.small_src.empty())
			{
				img->setAttributeValue("srcset", drawn.image.small_src + " " + std::to_string(drawn.image.small_width) +
				                                   "w, " + drawn.image.src + " " + std::to_string(drawn.image.width) +
				                                   "w");
				img->setAttributeValue("sizes", sizes_for(drawn.image.width, drawn.image.height, display));
			}
			photos.push_back({.image   = std::move(drawn.widget),
			                  .caption = item.caption,
			                  .width   = drawn.image.width,
			                  .height  = drawn.image.height});
		}
		return photos;
	}

	Wt::WContainerWidget* add_gallery(Wt::WContainerWidget* parent, std::vector<gallery_photo> photos,
	                                  content::gallery_display display, std::string_view id_prefix,
	                                  std::string_view labelled_by, std::string_view name)
	{
		if(photos.empty())
		{
			return nullptr;
		}
		const auto count = photos.size();

		auto* const gallery = parent->addNew<Wt::WContainerWidget>();
		gallery->setStyleClass("gallery");
		if(const auto marked = display_class(display, count); !marked.empty())
		{
			gallery->addStyleClass(std::string{marked});
		}
		gallery->setAttributeValue("data-display", std::string{content::to_string(display)});
		gallery->setAttributeValue("data-count", std::to_string(count));

		const auto            track_id = std::string{id_prefix} + "-track";
		Wt::WContainerWidget* holder   = gallery;
		Wt::WContainerWidget* track    = nullptr;
		if(may_scroll(display, count))
		{
			// The strip's box, which scrolls; in a grid (Automatic on a wide
			// screen) it is only a box.
			holder = add_scroll_region(gallery, labelled_by, "gallery-track");
			holder->setId(track_id);
			track = holder;
			// A Strip is always a strip: with scripts the stylesheet centres
			// it from its first frame (_sections.scss), so gallery_strip.js's
			// first run moves nothing.
			if(display == content::gallery_display::strip)
			{
				holder->setAttributeValue("data-strip", "strip");
			}
		}

		auto* const list = holder->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("gallery-items");
		// The last photo's shape, for the room after it that lets it reach
		// the middle of a centred strip (_sections.scss).
		if(track != nullptr)
		{
			list->setAttributeValue(
			  "style", "--last-ratio: " + number(ratio_of(photos.back().width, photos.back().height)) + ";");
		}

		for(auto& photo: photos)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setAttributeValue("style", "--ratio: " + number(ratio_of(photo.width, photo.height)) + ";");

			auto* const figure = item->addNew<Wt::WContainerWidget>();
			figure->setHtmlTagName("figure");
			figure->setStyleClass(shown_whole_in_grid(photo.width, photo.height) ? "gallery-photo is-contain"
			                                                                     : "gallery-photo is-cover");
			figure->addWidget(std::move(photo.image));
			if(content::is_shown_text(photo.caption))
			{
				add_tagged(figure, "figcaption", photo.caption);
			}
		}

		if(track == nullptr)
		{
			return nullptr;
		}
		// Previous and Next, only with scripts (gallery_strip.js scrolls the
		// track by one photo; nothing here moves on its own). Without them
		// the strip scrolls by itself, so there is nothing to say instead.
		const std::string label{name};
		gallery->addNew<scripted_slot>(
		  [track_id, label](Wt::WContainerWidget* slot) {
			  slot->setStyleClass("gallery-controls");
			  for(const auto& [word, step, glyph]:
			      {std::tuple{"Previous", "-1", icon::chevron_left}, std::tuple{"Next", "1", icon::chevron_right}})
			  {
				  // Icon only: the name says which gallery, the tooltip is the short form.
				  auto* const button =
				    add_icon_button(slot, glyph, std::string{word} + " photo in " + label, std::string{word} + " photo");
				  button->setAttributeValue("data-gallery-step", step);
				  button->setAttributeValue("aria-controls", track_id);
				  // A strip starts at its first photo: nothing before it.
				  if(std::string_view{step} == "-1")
				  {
					  button->setAttributeValue("aria-disabled", "true");
				  }
			  }
		  },
		  [](Wt::WContainerWidget*) {});
		return track;
	}
} // namespace ui
