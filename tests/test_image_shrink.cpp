#include <vips/vips.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>
#include <cmath>

#include "media/image_shrink.hpp"
#include "media/small_copy.hpp"
#include <algorithm>
#include "media/upload_guard.hpp"
#include "png_fixtures.hpp"

namespace
{
	struct vips_init_once
	{
		vips_init_once() { media::init_vips(); }
	} const init_once;

	struct image_holder
	{
		VipsImage* image{nullptr};
		~image_holder()
		{
			if(image != nullptr)
			{
				g_object_unref(image);
			}
		}
	};

	std::string take(void* data, std::size_t size)
	{
		std::string out(static_cast<const char*>(data), size);
		g_free(data);
		return out;
	}

	// A three-band 8-bit image with a gradient, so it is not trivially flat.
	VipsImage* gradient(int width, int height)
	{
		VipsImage* base = nullptr;
		REQUIRE(vips_xyz(&base, width, height, nullptr) == 0);
		VipsImage* red = nullptr;
		REQUIRE(vips_extract_band(base, &red, 0, nullptr) == 0);
		VipsImage* scaled = nullptr;
		REQUIRE(vips_linear1(red, &scaled, 255.0 / width, 0.0, nullptr) == 0);
		VipsImage* bytes = nullptr;
		REQUIRE(vips_cast(scaled, &bytes, VIPS_FORMAT_UCHAR, nullptr) == 0);
		VipsImage* rgb = nullptr;
		REQUIRE(vips_bandjoin_const1(bytes, &rgb, 90.0, nullptr) == 0);
		VipsImage* rgb3 = nullptr;
		REQUIRE(vips_bandjoin_const1(rgb, &rgb3, 40.0, nullptr) == 0);
		VipsImage* tagged = nullptr;
		REQUIRE(vips_copy(rgb3, &tagged, "interpretation", VIPS_INTERPRETATION_sRGB, nullptr) == 0);
		for(auto* each: {base, red, scaled, bytes, rgb, rgb3})
		{
			g_object_unref(each);
		}
		return tagged;
	}

	std::string make_jpeg(int width, int height, int orientation = 0, const std::string& icc = {})
	{
		image_holder img{gradient(width, height)};
		if(orientation != 0)
		{
			vips_image_set_int(img.image, VIPS_META_ORIENTATION, orientation);
		}
		if(!icc.empty())
		{
			vips_image_set_blob(img.image, VIPS_META_ICC_NAME, nullptr, icc.data(), icc.size());
		}
		void*       data = nullptr;
		std::size_t size = 0;
		REQUIRE(vips_jpegsave_buffer(img.image, &data, &size, "Q", 90, nullptr) == 0);
		return take(data, size);
	}

	std::string make_png16(int width, int height)
	{
		image_holder img{gradient(width, height)};
		VipsImage*   wide = nullptr;
		REQUIRE(vips_cast(img.image, &wide, VIPS_FORMAT_USHORT, nullptr) == 0);
		image_holder holder{wide};
		void*        data = nullptr;
		std::size_t  size = 0;
		REQUIRE(vips_pngsave_buffer(wide, &data, &size, nullptr) == 0);
		return take(data, size);
	}

	std::string make_webp(int width, int height)
	{
		image_holder img{gradient(width, height)};
		void*        data = nullptr;
		std::size_t  size = 0;
		REQUIRE(vips_webpsave_buffer(img.image, &data, &size, nullptr) == 0);
		return take(data, size);
	}

	std::string be16(std::uint32_t v)
	{
		return {static_cast<char>(v >> 8), static_cast<char>(v)};
	}
	std::string be32s(std::uint32_t v)
	{
		return {static_cast<char>(v >> 24), static_cast<char>(v >> 16), static_cast<char>(v >> 8),
		        static_cast<char>(v)};
	}
	std::string s15f16(double v)
	{
		return be32s(static_cast<std::uint32_t>(static_cast<std::int32_t>(v * 65536.0)));
	}

	// A minimal matrix/TRC RGB profile with Display P3's primaries (D50
	// adapted) and a 2.2 gamma: enough for a real colour conversion.
	std::string display_p3_profile()
	{
		const auto xyz = [](double x, double y, double z) {
			return std::string("XYZ \0\0\0\0", 8) + s15f16(x) + s15f16(y) + s15f16(z);
		};
		const std::string gamma = std::string("curv\0\0\0\0", 8) + be32s(1) + be16(0x0233) + be16(0);
		const std::string text  = std::string("text\0\0\0\0", 8) + "none" + std::string(1, '\0');
		const std::string desc  = std::string("desc\0\0\0\0", 8) + be32s(3) + "P3" + std::string(1, '\0') +
		                         std::string(4 + 4 + 2 + 1 + 67, '\0');

		struct tag
		{
			std::string sig;
			std::string data;
		};
		const std::vector<tag> tags{{"desc", desc},
		                            {"cprt", text},
		                            {"wtpt", xyz(0.9642, 1.0, 0.8249)},
		                            {"rXYZ", xyz(0.5151, 0.2412, -0.0011)},
		                            {"gXYZ", xyz(0.2920, 0.6922, 0.0419)},
		                            {"bXYZ", xyz(0.1571, 0.0666, 0.7841)},
		                            {"rTRC", gamma},
		                            {"gTRC", gamma},
		                            {"bTRC", gamma}};

		std::string   table = be32s(static_cast<std::uint32_t>(tags.size()));
		std::string   body;
		std::uint32_t offset = 128 + 4 + 12 * static_cast<std::uint32_t>(tags.size());
		for(const auto& t: tags)
		{
			std::string data = t.data;
			while(data.size() % 4 != 0)
			{
				data.push_back('\0');
			}
			table += t.sig + be32s(offset) + be32s(static_cast<std::uint32_t>(t.data.size()));
			body += data;
			offset += static_cast<std::uint32_t>(data.size());
		}

		std::string header(128, '\0');
		const auto  put = [&](std::size_t at, const std::string& v) { header.replace(at, v.size(), v); };
		put(0, be32s(offset));
		put(8, be32s(0x02100000));
		put(12, "mntr");
		put(16, "RGB ");
		put(20, "XYZ ");
		put(36, "acsp");
		put(68, s15f16(0.9642) + s15f16(1.0) + s15f16(0.8249));
		return header + table + body;
	}

	// The 'Exif' header inside an APP1 segment, anywhere in the file.
	bool has_exif(const std::string& jpeg)
	{
		return jpeg.find(std::string("Exif\0\0", 6)) != std::string::npos;
	}

	std::vector<double> pixel_at(const std::string& bytes, int x, int y)
	{
		VipsImage* image = vips_image_new_from_buffer(bytes.data(), bytes.size(), "", nullptr);
		REQUIRE(image != nullptr);
		image_holder holder{image};
		double*      values = nullptr;
		int          n      = 0;
		REQUIRE(vips_getpoint(image, &values, &n, x, y, nullptr) == 0);
		std::vector<double> out(values, values + n);
		g_free(values);
		return out;
	}

	bool has_icc(const std::string& bytes)
	{
		VipsImage* image = vips_image_new_from_buffer(bytes.data(), bytes.size(), "", nullptr);
		REQUIRE(image != nullptr);
		image_holder holder{image};
		return vips_image_get_typeof(image, VIPS_META_ICC_NAME) != 0;
	}
} // namespace

TEST_CASE("a 4000x3000 JPEG comes back 2400x1800", "[image_shrink]")
{
	const auto result = media::shrink_image(make_jpeg(4000, 3000));
	REQUIRE(result.error.empty());
	CHECK(result.width == 2400);
	CHECK(result.height == 1800);
	CHECK(media::sniff(result.bytes) == media::image_kind::jpeg);
}

TEST_CASE("a 1200x800 PNG is returned unscaled but re-encoded", "[image_shrink]")
{
	const auto input  = make_png16(1200, 800);
	const auto result = media::shrink_image(input);
	REQUIRE(result.error.empty());
	CHECK(result.width == 1200);
	CHECK(result.height == 800);
	CHECK(media::sniff(result.bytes) == media::image_kind::png);
	CHECK(result.bytes != input);
}

TEST_CASE("a WebP is shrunk and stays a WebP", "[image_shrink]")
{
	const auto result = media::shrink_image(make_webp(3000, 1000));
	REQUIRE(result.error.empty());
	CHECK(result.width == 2400);
	CHECK(result.height == 800);
	CHECK(media::sniff(result.bytes) == media::image_kind::webp);
}

TEST_CASE("orientation 6 is applied", "[image_shrink]")
{
	const auto result = media::shrink_image(make_jpeg(3000, 2000, 6));
	REQUIRE(result.error.empty());
	CHECK(result.width == 1600);
	CHECK(result.height == 2400);
}

TEST_CASE("output carries no EXIF", "[image_shrink]")
{
	const auto input = make_jpeg(800, 600, 6);
	REQUIRE(has_exif(input));
	const auto result = media::shrink_image(input);
	REQUIRE(result.error.empty());
	CHECK_FALSE(has_exif(result.bytes));
	CHECK(media::strip_metadata(result.bytes).bytes == result.bytes);
}

TEST_CASE("over 100 megapixels is refused before decoding", "[image_shrink]")
{
	// A genuinely decodable 10001x10000 greyscale PNG (100,010,000 pixels, a
	// few hundred KB once deflated), so only the pixel bound can refuse it.
	VipsImage* black = nullptr;
	REQUIRE(vips_black(&black, 10001, 10000, nullptr) == 0);
	void*       data = nullptr;
	std::size_t size = 0;
	REQUIRE(vips_pngsave_buffer(black, &data, &size, "compression", 9, nullptr) == 0);
	g_object_unref(black);
	const std::string png    = take(data, size);
	const auto        start  = std::chrono::steady_clock::now();
	const auto        result = media::shrink_image(png);
	CHECK(result.error.find("100 megapixels") != std::string::npos);
	CHECK(result.bytes.empty());
	CHECK(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
}

TEST_CASE("an SVG is refused", "[image_shrink]")
{
	const auto result = media::shrink_image(R"(<svg xmlns="http://www.w3.org/2000/svg" width="1" height="1"/>)");
	CHECK_FALSE(result.error.empty());
}

TEST_CASE("garbage is refused", "[image_shrink]")
{
	CHECK_FALSE(media::shrink_image("definitely not an image").error.empty());
	CHECK_FALSE(media::shrink_image("").error.empty());
	const auto truncated = make_jpeg(400, 300).substr(0, 300);
	CHECK_FALSE(media::shrink_image(truncated).error.empty());
}

TEST_CASE("a Display-P3 tagged JPEG comes back sRGB", "[image_shrink]")
{
	// A saturated P3 red-ish pixel: in P3 it is less saturated than the same
	// numbers in sRGB, so a real conversion changes the values.
	const auto input = make_jpeg(300, 200, 0, display_p3_profile());
	REQUIRE(has_icc(input));
	const auto result = media::shrink_image(input);
	REQUIRE(result.error.empty());
	CHECK_FALSE(has_icc(result.bytes));

	const auto before = pixel_at(input, 250, 100);
	const auto after  = pixel_at(result.bytes, 250, 100);
	REQUIRE(before.size() == 3);
	REQUIRE(after.size() == 3);
	const double moved =
	  std::abs(before[0] - after[0]) + std::abs(before[1] - after[1]) + std::abs(before[2] - after[2]);
	CHECK(moved > 6.0);
}

TEST_CASE("image_size reads a raster's size from its header, turned as it is shown", "[image_shrink][image_size]")
{
	const auto jpeg = media::image_size(make_jpeg(3000, 2000));
	REQUIRE(jpeg.has_value());
	CHECK(jpeg->width == 3000);
	CHECK(jpeg->height == 2000);

	// Orientation 6 is drawn turned a quarter: the browser shows it 2000 wide.
	const auto turned = media::image_size(make_jpeg(3000, 2000, 6));
	REQUIRE(turned.has_value());
	CHECK(turned->width == 2000);
	CHECK(turned->height == 3000);

	const auto png = media::image_size(make_png16(1200, 800));
	REQUIRE(png.has_value());
	CHECK(png->width == 1200);
	CHECK(png->height == 800);

	const auto webp = media::image_size(make_webp(640, 480));
	REQUIRE(webp.has_value());
	CHECK(webp->width == 640);

	// An SVG has no pixel size to read, and garbage none at all.
	CHECK_FALSE(
	  media::image_size(R"(<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10"/>)").has_value());
	CHECK_FALSE(media::image_size("not an image").has_value());
}

TEST_CASE("prepare_upload refuses a damaged raster with strip_metadata's sentence",
          "[image_shrink][prepare_upload]")
{
	// Truncated: the scan data cut short and no end-of-image marker. libvips
	// would decode it leniently and pad it grey; the structure check is what
	// refuses it.
	// A truncated JPEG: its scan cut short, no end-of-image marker (what an
	// interrupted copy leaves). libvips decodes it leniently and pads it grey;
	// the structure check refuses it, with its own sentence.
	auto jpeg = make_jpeg(800, 600);
	REQUIRE(jpeg.ends_with("\xff\xd9"));
	for(const auto keep: {jpeg.size() - 2, jpeg.size() * 2 / 3})
	{
		const auto cut       = jpeg.substr(0, keep);
		const auto truncated = media::prepare_upload(cut);
		CHECK(truncated.error == "That JPEG is incomplete and was not uploaded.");
		CHECK(truncated.error == media::strip_metadata(cut).error);
		CHECK(truncated.bytes.empty());
	}

	// One byte inside the IDAT data changed: its CRC no longer matches.
	auto       png  = make_png16(400, 300);
	const auto idat = png.find("IDAT");
	REQUIRE(idat != std::string::npos);
	png[idat + 4 + 10] = static_cast<char>(png[idat + 4 + 10] ^ 0x5a);
	const auto damaged = media::prepare_upload(png);
	CHECK(damaged.error ==
	      "That PNG is damaged — one of its internal checksums does not match — and was not uploaded.");
	CHECK(damaged.bytes.empty());

	// A whole raster still goes through: shrink's re-encode of the original.
	const auto whole = media::prepare_upload(make_jpeg(800, 600));
	CHECK(whole.error.empty());
	CHECK(whole.width == 800);
}

TEST_CASE("make_small_copy is 800 on the long side, in the same format, as small_copy_size says",
          "[image_shrink][small_copy]")
{
	struct shape
	{
		std::string       bytes;
		media::image_kind kind;
		int               width;
		int               height;
	};
	for(const auto& [bytes, kind, width, height]: {shape{make_jpeg(2400, 1080), media::image_kind::jpeg, 2400, 1080},
	                                               shape{make_png16(1080, 2400), media::image_kind::png, 1080, 2400},
	                                               shape{make_webp(2400, 600), media::image_kind::webp, 2400, 600},
	                                               shape{make_jpeg(1000, 999), media::image_kind::jpeg, 1000, 999}})
	{
		INFO(width << "x" << height);
		const auto copy = media::make_small_copy(bytes);
		REQUIRE(copy.error.empty());
		CHECK(media::sniff(copy.bytes) == kind);
		const auto expected = media::small_copy_size(width, height);
		CHECK(copy.width == expected.width);
		CHECK(copy.height == expected.height);
		CHECK(std::max(copy.width, copy.height) == 800);
	}
	CHECK_FALSE(media::make_small_copy("<svg xmlns=\"http://www.w3.org/2000/svg\"/>").error.empty());
	CHECK_FALSE(media::make_small_copy("garbage").error.empty());
}
