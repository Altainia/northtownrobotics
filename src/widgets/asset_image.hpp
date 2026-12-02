#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "media/image_source.hpp"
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
// thrown, and the caller renders nothing.
resolved_image resolve_image(image_source& images, const std::string& asset_key);
// The live image list (live_images): what a visitor's page draws.
resolved_image resolve_image(media_db& media, const std::string& asset_key);

// An <img> when the key resolves, otherwise nullptr: a public page shows only
// what is there, so a missing image is no frame and no announcement. Every
// caller skips a null. The unresolved key is written to stderr ("media:
// unresolved asset key '<key>'"), which the e2e suite fails on, and the admin
// "Missing" worklist is where the team sees the gap.
// For a preview, a key the draft's overlay resolves (a tray photo it places)
// is resolved, and is not logged.
std::unique_ptr<Wt::WWidget> make_asset_image(image_source& images, const std::string& asset_key);
std::unique_ptr<Wt::WWidget> make_asset_image(media_db& media, const std::string& asset_key);
