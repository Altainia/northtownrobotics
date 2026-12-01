#include "asset_image.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WImage.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <iostream>

resolved_image resolve_image(image_source& images, const std::string& asset_key)
{
	resolved_image out;
	if(asset_key.empty())
	{
		out.alt = "Image not available";
		return out;
	}

	const auto asset = images.find_asset(asset_key);
	if(!asset.has_value())
	{
		out.alt = "Image not available";
		return out;
	}

	out.resolved = true;
	out.src      = images.url_for(*asset);
	out.alt      = asset->alt_text;
	out.width    = asset->width;
	out.height   = asset->height;
	return out;
}

resolved_image resolve_image(media_db& media, const std::string& asset_key)
{
	live_images live{media};
	return resolve_image(live, asset_key);
}

std::unique_ptr<Wt::WWidget> make_asset_image(media_db& media, const std::string& asset_key)
{
	live_images live{media};
	return make_asset_image(live, asset_key);
}

std::unique_ptr<Wt::WWidget> make_asset_image(image_source& images, const std::string& asset_key)
{
	const auto image = resolve_image(images, asset_key);

	if(!image.resolved)
	{
		std::cerr << "media: unresolved asset key '" << asset_key << "'\n";
		return nullptr;
	}

	auto img = std::make_unique<Wt::WImage>(Wt::WLink{image.src}, image.alt);
	if(image.width > 0 && image.height > 0)
	{
		// Explicit dimensions reserve layout space and prevent content shift.
		img->setAttributeValue("width", std::to_string(image.width));
		img->setAttributeValue("height", std::to_string(image.height));
	}
	img->setAttributeValue("loading", "lazy");
	return img;
}
