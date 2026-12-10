#pragma once

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <string_view>

#include "text.hpp"

// A listed raster image's smaller copy, for the gallery's srcset: the same
// picture at small_copy_long_side on its long side, stored beside it as
// img/<name>.800.<ext> and served from the same place. Made when the image
// reaches img/ (an upload's or a tray photo's publish step, an adoption) and
// by the startup fill-in for any listed image without one; removed with its
// image. Only for a raster whose long side is larger than that: an SVG has no
// pixels to resize, and a small photo is its own copy.
//
// Pure, no Wt, no filesystem: the names and the size. media_store.hpp writes
// and removes the files; the scan records whether each copy is there
// (asset_entry::small_copy), and only then is it offered.
namespace media
{
	inline constexpr int small_copy_long_side = 800;

	namespace detail
	{
		inline constexpr std::string_view small_copy_infix = ".800";

		// The extension, with its dot, when it is a raster's (any case).
		inline std::optional<std::string_view> raster_extension(std::string_view path)
		{
			const auto dot   = path.rfind('.');
			const auto slash = path.rfind('/');
			if(dot == std::string_view::npos || (slash != std::string_view::npos && dot < slash))
			{
				return std::nullopt;
			}
			const auto ext = path.substr(dot);
			for(const std::string_view raster: {".jpg", ".jpeg", ".png", ".webp"})
			{
				if(text::iequals(ext, raster))
				{
					return ext;
				}
			}
			return std::nullopt;
		}
	} // namespace detail

	// "img/<name>.800.<ext>" for "img/<name>.<ext>", a raster under img/ that
	// is not itself a copy; nullopt for anything else (an SVG, a pending/
	// path, a copy).
	inline std::optional<std::string> small_copy_path(std::string_view relative)
	{
		if(!relative.starts_with("img/"))
		{
			return std::nullopt;
		}
		const auto ext = detail::raster_extension(relative);
		if(!ext.has_value())
		{
			return std::nullopt;
		}
		const auto stem = relative.substr(0, relative.size() - ext->size());
		if(stem.ends_with(detail::small_copy_infix) || stem == "img/" || stem.ends_with("/"))
		{
			return std::nullopt;
		}
		return std::string{stem} + std::string{detail::small_copy_infix} + std::string{*ext};
	}

	// The image a copy's path is the copy of: "img/<name>.<ext>" for
	// "img/<name>.800.<ext>"; nullopt for a path that is not a copy's.
	inline std::optional<std::string> original_of_small_copy(std::string_view relative)
	{
		if(!relative.starts_with("img/"))
		{
			return std::nullopt;
		}
		const auto ext = detail::raster_extension(relative);
		if(!ext.has_value())
		{
			return std::nullopt;
		}
		const auto stem = relative.substr(0, relative.size() - ext->size());
		if(!stem.ends_with(detail::small_copy_infix))
		{
			return std::nullopt;
		}
		const auto original =
		  std::string{stem.substr(0, stem.size() - detail::small_copy_infix.size())} + std::string{*ext};
		// The original's own copy is this path, or it is no copy at all.
		return small_copy_path(original) == std::string{relative} ? std::optional{original} : std::nullopt;
	}

	// Whether an image this size gets a copy: larger than the copy on its
	// long side.
	inline bool wants_small_copy(int width, int height)
	{
		return width > 0 && height > 0 && std::max(width, height) > small_copy_long_side;
	}

	struct small_copy_dimensions
	{
		int width{0};
		int height{0};
	};

	// The copy's size for an image `width` by `height`: the long side
	// small_copy_long_side, the other in proportion (rounded, at least 1),
	// as libvips' thumbnail makes it.
	inline small_copy_dimensions small_copy_size(int width, int height)
	{
		if(!wants_small_copy(width, height))
		{
			return {width, height};
		}
		const auto scale = static_cast<double>(small_copy_long_side) / std::max(width, height);
		const auto other = [scale](int side) { return std::max(1, static_cast<int>(std::lround(side * scale))); };
		return width >= height ? small_copy_dimensions{small_copy_long_side, other(height)}
		                       : small_copy_dimensions{other(width), small_copy_long_side};
	}
} // namespace media
