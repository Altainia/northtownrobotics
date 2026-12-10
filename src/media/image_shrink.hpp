#pragma once

#include <cstddef>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "media/request_limit.hpp"
#include "media/upload_guard.hpp"

namespace media
{
	// What a request may carry: a phone's full-resolution original. The stored
	// file is held to max_upload_bytes (upload_guard.hpp) after shrinking.
	inline constexpr std::size_t max_received_bytes = 40u * 1024u * 1024u;

	// The size every image upload's help text states: the smaller of what the
	// shrinker takes (max_received_bytes) and what the running server accepts
	// in one request (max-request-size, less request_margin_bytes), never
	// below 1 MB. Stating the shrinker's 40 MB on a server that refuses 10 MB
	// promised what Wt then refused with no word of why. The refusals keep
	// their own sentences (prepare_upload's, server_refused_sentence).
	inline std::int64_t stated_upload_limit_bytes();

	// What the running server accepts in one request, as a help text states
	// it: max-request-size less request_margin_bytes, never below 1 MB. A
	// screen sending several files in one request (the Photos tab) states it
	// for them all, apart from each file's stated_upload_limit_bytes.
	inline std::int64_t stated_request_limit_bytes()
	{
		constexpr std::int64_t one_mb = 1024 * 1024;
		return std::max<std::int64_t>(max_request_bytes() - request_margin_bytes, one_mb);
	}

	inline std::int64_t stated_upload_limit_bytes()
	{
		return std::min<std::int64_t>(static_cast<std::int64_t>(max_received_bytes), stated_request_limit_bytes());
	}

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

	// shrink_image's pipeline to small_copy_long_side (small_copy.hpp): a
	// listed image's smaller copy, made from the stored file. The same
	// format; an SVG or anything unreadable is refused with error set. Its
	// size is small_copy_size's for an image larger than the copy; a smaller
	// one comes back its own size. libvips 8.15's API only.
	shrink_result make_small_copy(std::string_view bytes);

	struct image_dimensions
	{
		int width{0};
		int height{0};
	};

	// A JPEG, PNG or WebP's size as it is drawn: its header's, turned for an
	// EXIF orientation of 5 to 8 (a quarter turn), as a browser shows it.
	// Decodes no pixel. nullopt for an SVG (no pixel size), anything else
	// that is not a raster image, or a header that does not read. Never
	// throws. libvips 8.15's API only.
	std::optional<image_dimensions> image_size(std::string_view bytes);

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
	// sniff, strip_metadata as the gate for every kind (for a raster, the
	// structure check that refuses a truncated or damaged file; only an
	// SVG's output, the cleaner's rebuild, is kept), shrink_image on the
	// ORIGINAL bytes for a raster (stripping removes the orientation and
	// profile shrink needs), and the 8 MB limit on what is stored. Used by
	// /admin/media's upload and the photo tray.
	prepared_upload prepare_upload(std::string_view bytes);
} // namespace media
