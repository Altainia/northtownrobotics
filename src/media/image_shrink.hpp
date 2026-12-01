#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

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
} // namespace media
