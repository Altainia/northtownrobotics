#include "asset_image.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <iostream>

#include "media/small_copy.hpp"

resolved_image resolve_image(image_source& images, const std::string& asset_key,
                             const std::optional<media::place_words>& words)
{
	resolved_image out;
	if(asset_key.empty() || images.withheld(asset_key).has_value())
	{
		return out;
	}
	const auto asset = images.find_asset(asset_key);
	if(!asset.has_value())
	{
		return out;
	}
	if(!words.has_value() || !words->described())
	{
		out.undescribed = true;
		return out;
	}

	out.resolved = true;
	out.src      = images.url_for(*asset);
	out.alt      = words->decorative ? std::string{} : words->alt_text;
	out.width    = asset->width;
	out.height   = asset->height;
	if(const auto copy = media::small_copy_path(asset->path);
	   asset->small_copy && copy.has_value() && media::wants_small_copy(asset->width, asset->height))
	{
		auto small        = *asset;
		small.path        = *copy;
		out.small_src     = images.url_for(small);
		out.small_width   = media::small_copy_size(asset->width, asset->height).width;
	}
	return out;
}

std::unique_ptr<Wt::WWidget> make_asset_image(image_source& images, const std::string& asset_key,
                                              const std::optional<media::place_words>& words)
{
	return draw_asset_image(images, asset_key, words).widget;
}

drawn_image draw_asset_image(image_source& images, const std::string& asset_key,
                             const std::optional<media::place_words>& words)
{
	// Withheld from this viewer: words in its place, no picture and no alt
	// text, and nothing logged — the key is not missing.
	if(const auto stand_in_words = images.withheld(asset_key); stand_in_words.has_value())
	{
		// Plain before the text, so it is escaped (ui_text.hpp's rule).
		auto stand_in = std::make_unique<Wt::WText>();
		stand_in->setTextFormat(Wt::TextFormat::Plain);
		stand_in->setText(Wt::WString::fromUTF8(*stand_in_words));
		stand_in->setInline(false);
		stand_in->setStyleClass("image-withheld");
		return {.widget = std::move(stand_in), .image = {}};
	}
	const auto image = resolve_image(images, asset_key, words);

	if(!image.resolved)
	{
		// An undescribed place is drawn as nothing, like a missing image,
		// but it is not one: the Missing descriptions worklist shows it.
		if(!image.undescribed)
		{
			std::cerr << "media: unresolved asset key '" << asset_key << "'\n";
		}
		return {};
	}

	auto img = std::make_unique<Wt::WImage>(Wt::WLink{image.src}, image.alt);
	// WImage always writes alt, so a Decorative image's is alt="", never
	// missing (a screen reader would read its address).
	if(image.width > 0 && image.height > 0)
	{
		// Explicit dimensions reserve layout space and prevent content shift.
		img->setAttributeValue("width", std::to_string(image.width));
		img->setAttributeValue("height", std::to_string(image.height));
	}
	img->setAttributeValue("loading", "lazy");
	return {.widget = std::move(img), .image = image};
}
