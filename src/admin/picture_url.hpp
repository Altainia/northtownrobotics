#pragma once

#include <string>

#include "media/asset.hpp"
#include "media/media_store.hpp"
#include "media/small_copy.hpp"
#include "paths.hpp"

namespace admin
{
	// An image's public address, at full size or as a tile or card draws it
	// (the 800 px copy when the scan found one); empty for an unfinished
	// upload, which has none yet. The media library's tiles and the people
	// screen's cards.
	inline std::string picture_url(const asset_entry& asset, bool small)
	{
		if(media::is_pending_path(asset.path))
		{
			return {};
		}
		auto path = asset.path;
		if(small && asset.small_copy)
		{
			if(const auto copy = media::small_copy_path(path); copy.has_value())
			{
				path = *copy;
			}
		}
		return std::string{paths::media_prefix} + path;
	}
} // namespace admin
