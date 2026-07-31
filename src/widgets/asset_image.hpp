#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "media/media_db.hpp"

struct resolved_image
{
	bool        resolved{false};
	std::string src;
	std::string alt;
	int         width{0};
	int         height{0};
};

// Look up an asset key in the media store. Assets live outside the build, so a
// key can legitimately be unresolved at runtime; that is reported rather than
// thrown, and the caller renders a placeholder.
resolved_image resolve_image(media_db& media, const std::string& asset_key);

// An <img> when the key resolves, otherwise an accessible placeholder that
// announces the missing image instead of rendering a broken one.
std::unique_ptr<Wt::WWidget> make_asset_image(media_db& media, const std::string& asset_key);
