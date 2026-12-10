#pragma once

// Real, decodable images made with libvips, for tests whose code under test
// decodes and re-encodes what it is given (media::prepare_upload, and so the
// task attachment guard and the comment thread's upload). A hand-built
// signature-and-chunks fixture (png_fixtures.hpp) passes the sniff and the
// strip but not shrink_image, which decodes the pixels.

#include <vips/vips.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cstddef>
#include <string>

#include "media/image_shrink.hpp"

namespace vips_fixtures
{
	inline void init()
	{
		media::init_vips();
	}

	inline std::string take(void* data, std::size_t size)
	{
		std::string out(static_cast<const char*>(data), size);
		g_free(data);
		return out;
	}

	// A three-band image of one grey, carrying an EXIF block (libvips writes
	// the orientation as EXIF), so a stored copy's lack of one is a change.
	inline VipsImage* flat(int width, int height)
	{
		init();
		VipsImage* black = nullptr;
		REQUIRE(vips_black(&black, width, height, "bands", 3, nullptr) == 0);
		VipsImage* grey = nullptr;
		REQUIRE(vips_linear1(black, &grey, 1.0, 120.0, nullptr) == 0);
		VipsImage* bytes = nullptr;
		REQUIRE(vips_cast(grey, &bytes, VIPS_FORMAT_UCHAR, nullptr) == 0);
		g_object_unref(black);
		g_object_unref(grey);
		vips_image_set_int(bytes, VIPS_META_ORIENTATION, 1);
		return bytes;
	}

	inline std::string make_jpeg(int width, int height)
	{
		VipsImage*  img  = flat(width, height);
		void*       data = nullptr;
		std::size_t size = 0;
		REQUIRE(vips_jpegsave_buffer(img, &data, &size, "Q", 85, nullptr) == 0);
		g_object_unref(img);
		return take(data, size);
	}

	inline std::string make_png(int width, int height)
	{
		VipsImage*  img  = flat(width, height);
		void*       data = nullptr;
		std::size_t size = 0;
		REQUIRE(vips_pngsave_buffer(img, &data, &size, nullptr) == 0);
		g_object_unref(img);
		return take(data, size);
	}

	inline std::string make_webp(int width, int height)
	{
		VipsImage*  img  = flat(width, height);
		void*       data = nullptr;
		std::size_t size = 0;
		REQUIRE(vips_webpsave_buffer(img, &data, &size, "Q", 80, nullptr) == 0);
		g_object_unref(img);
		return take(data, size);
	}

	// A phone photograph's shape: 6000 x 4000 pixels of noise (which does not
	// compress away), then COM segments after SOI until the file is exactly
	// `target_bytes`, so a test can name the size it means.
	inline std::string phone_jpeg(std::size_t target_bytes)
	{
		init();
		VipsImage* noise = nullptr;
		REQUIRE(vips_gaussnoise(&noise, 6000, 4000, "sigma", 40.0, "mean", 128.0, nullptr) == 0);
		VipsImage* bytes = nullptr;
		REQUIRE(vips_cast(noise, &bytes, VIPS_FORMAT_UCHAR, nullptr) == 0);
		VipsImage* bands[3] = {bytes, bytes, bytes};
		VipsImage* rgb      = nullptr;
		REQUIRE(vips_bandjoin(bands, &rgb, 3, nullptr) == 0);
		VipsImage* tagged = nullptr;
		REQUIRE(vips_copy(rgb, &tagged, "interpretation", VIPS_INTERPRETATION_sRGB, nullptr) == 0);
		void*       data = nullptr;
		std::size_t size = 0;
		REQUIRE(vips_jpegsave_buffer(tagged, &data, &size, "Q", 90, nullptr) == 0);
		for(auto* each: {noise, bytes, rgb, tagged})
		{
			g_object_unref(each);
		}
		auto encoded = take(data, size);
		REQUIRE(encoded.size() <= target_bytes);

		// Each COM segment is FF FE, a two-byte length counting itself, and
		// up to 65533 bytes of comment.
		std::string padding;
		auto        missing = target_bytes - encoded.size();
		while(missing > 0)
		{
			REQUIRE(missing >= 4);
			auto body = std::min<std::size_t>(missing - 4, 65533);
			// Never leave a remainder too small for a segment of its own.
			if(const auto left = missing - 4 - body; left > 0 && left < 4)
			{
				body -= 4;
			}
			const auto length = body + 2;
			padding.push_back('\xFF');
			padding.push_back('\xFE');
			padding.push_back(static_cast<char>((length >> 8) & 0xFF));
			padding.push_back(static_cast<char>(length & 0xFF));
			padding.append(body, 'c');
			missing -= body + 4;
		}
		encoded.insert(2, padding);
		return encoded;
	}

	inline int width_of(const std::string& bytes)
	{
		init();
		VipsImage* img = vips_image_new_from_buffer(bytes.data(), bytes.size(), "", nullptr);
		REQUIRE(img != nullptr);
		const auto w = vips_image_get_width(img);
		g_object_unref(img);
		return w;
	}
} // namespace vips_fixtures
