#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "media/upload_guard.hpp"

namespace media
{
	// What a request may carry: a phone's full-resolution original. The stored
	// file is held to max_upload_bytes (upload_guard.hpp) after shrinking.
	inline constexpr std::size_t max_received_bytes = 40u * 1024u * 1024u;

	// The long side a raster upload is scaled down to, when it is larger.
	inline constexpr int shrink_long_side = 2400;

	// Refused from the header, before any pixel is decoded: a small file can
	// declare a bitmap of billions of pixels.
	inline constexpr std::uint64_t max_pixels = 100'000'000;

	struct shrink_result
	{
		// The re-encoded image. Empty when error is non-empty.
		std::string bytes;
		// Non-empty means refused; a sentence a coach can act on.
		std::string error;
		// The stored dimensions.
		int width{0};
		int height{0};
	};

	// Initializes libvips once (idempotent, thread-safe). main() and tests call
	// it; shrink_image calls it too.
	void init_vips();

	// JPEG, PNG or WebP in, the same format out: orientation applied, converted
	// to sRGB (not merely relabelled), scaled so the long side is at most
	// shrink_long_side, every metadata block dropped. SVG and anything that does
	// not sniff as a raster image are refused with error set. Never throws.
	//
	// Pass the ORIGINAL bytes, not strip_metadata's: stripping removes the EXIF
	// orientation and the ICC profile this function needs, and the re-encode
	// drops all metadata anyway.
	//
	// libvips 8.15's API only (Ubuntu 24.04, the Docker runtime).
	shrink_result shrink_image(std::string_view bytes);

	struct prepared_upload
	{
		// Non-empty means refused (a sentence); nothing else is then set.
		std::string error;
		image_kind  kind{};
		// What is stored: a raster re-encoded by shrink_image, an SVG as the
		// cleaner rebuilt it.
		std::string bytes;
		// Raster pixel size; 0 for an SVG.
		int         width{0};
		int         height{0};
		// strip_metadata's notes (what an SVG lost), for the announcement.
		std::vector<std::string> notes;
	};

	// The alt-free half of every upload, written once: the 40 MB limit, the
	// sniff, strip_metadata as the gate and the SVG cleaner, shrink_image on
	// the ORIGINAL bytes for a raster (stripping removes the orientation and
	// profile shrink needs), and the 8 MB limit on what is stored. Used by
	// /admin/media's upload and the photo tray.
	prepared_upload prepare_upload(std::string_view bytes);
} // namespace media
