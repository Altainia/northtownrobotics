#include <catch2/catch_test_macros.hpp>
#include <string>

#include "png_fixtures.hpp"
#include "tasks/attachment_guard.hpp"
#include "webp_fixtures.hpp"

namespace
{
	// Mirrors test_upload_guard.cpp's own jpeg_builder: a JPEG assembled from
	// named segments, so a case can say what it is building rather than
	// carry an opaque blob. Not shared through a header the way the PNG
	// fixtures are (there is no jpeg_fixtures.hpp), because test_upload_guard
	// only extracted the PNG helpers when a second file needed them; this is
	// the same "each test file keeps its own private copy" pattern
	// png_fixtures.hpp's own comment documents.
	struct jpeg_builder
	{
		std::string bytes{"\xFF\xD8", 2}; // SOI

		jpeg_builder& segment(unsigned char marker, const std::string& payload)
		{
			bytes.push_back('\xFF');
			bytes.push_back(static_cast<char>(marker));
			const auto length = payload.size() + 2; // the length field counts itself
			bytes.push_back(static_cast<char>((length >> 8) & 0xFF));
			bytes.push_back(static_cast<char>(length & 0xFF));
			bytes += payload;
			return *this;
		}

		// SOS, then entropy-coded data, then EOI.
		jpeg_builder& scan(const std::string& entropy)
		{
			segment(0xDA, std::string(4, '\x01'));
			bytes += entropy;
			bytes += std::string{"\xFF\xD9", 2};
			return *this;
		}
	};

	bool contains(const std::string& haystack, const std::string& needle)
	{
		return haystack.find(needle) != std::string::npos;
	}

	std::string valid_jpeg_with_exif()
	{
		jpeg_builder builder;
		builder.segment(0xE1, std::string{"Exif\0\0", 6} + "GPSLatitude 41.8781 GPSLongitude -87.6298");
		builder.segment(0xDB, std::string(64, '\x10')); // DQT
		builder.segment(0xC0, std::string(15, '\x08')); // SOF0
		builder.segment(0xC4, std::string(20, '\x00')); // DHT
		builder.scan("entropy coded scan data");
		return builder.bytes;
	}

	std::string valid_png_with_exif()
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("eXIf", "GPSLatitude 41.8781 GPSLongitude -87.6298");
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");
		return builder.bytes;
	}
} // namespace

TEST_CASE("a JPEG is accepted and stripped of metadata", "[attachment]")
{
	const auto result = tasks::accept_attachment("shop_photo.jpg", valid_jpeg_with_exif());
	REQUIRE(result.has_value());
	CHECK(result->kind == "jpeg");
	CHECK(result->display_name == "shop_photo.jpg");
	// A student photographing a part in the shop is uploading the school's
	// GPS coordinates. That is why this exists.
	CHECK_FALSE(contains(result->bytes, "GPSLatitude"));
	CHECK_FALSE(contains(result->bytes, "GPSLongitude"));
	CHECK_FALSE(contains(result->bytes, "Exif"));
}

TEST_CASE("a PNG is accepted and stripped", "[attachment]")
{
	const auto result = tasks::accept_attachment("part.png", valid_png_with_exif());
	REQUIRE(result.has_value());
	CHECK(result->kind == "png");
	CHECK(result->display_name == "part.png");
	CHECK_FALSE(contains(result->bytes, "GPSLatitude"));
}

TEST_CASE("a .step file is accepted by extension and passes through byte for byte", "[attachment]")
{
	const std::string bytes = "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n";
	const auto result = tasks::accept_attachment("bracket.step", bytes);
	REQUIRE(result.has_value());
	CHECK(result->kind == "step");
	CHECK(result->bytes == bytes);
	CHECK(result->display_name == "bracket.step");
}

TEST_CASE("a .pdf, .stl, .f3d, .csv and .txt are each accepted", "[attachment]")
{
	SECTION("pdf")
	{
		const auto result = tasks::accept_attachment("drawing.pdf", "%PDF-1.4 not a real pdf");
		REQUIRE(result.has_value());
		CHECK(result->kind == "pdf");
	}
	SECTION("stl")
	{
		const auto result = tasks::accept_attachment("part.stl", "solid part\nendsolid part\n");
		REQUIRE(result.has_value());
		CHECK(result->kind == "stl");
	}
	SECTION("f3d")
	{
		const auto result = tasks::accept_attachment("assembly.f3d", "fusion360 archive bytes");
		REQUIRE(result.has_value());
		CHECK(result->kind == "f3d");
	}
	SECTION("csv")
	{
		const auto result = tasks::accept_attachment("scores.csv", "match,score\n1,42\n");
		REQUIRE(result.has_value());
		CHECK(result->kind == "csv");
	}
	SECTION("txt")
	{
		const auto result = tasks::accept_attachment("notes.txt", "wire the drivetrain before Thursday");
		REQUIRE(result.has_value());
		CHECK(result->kind == "txt");
	}
}

TEST_CASE("a .exe is refused as disallowed_type", "[attachment]")
{
	const auto result = tasks::accept_attachment("installer.exe", "MZ\x90\x00 not a real PE");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::disallowed_type);
}

TEST_CASE("a .html is refused as disallowed_type", "[attachment]")
{
	// The case that matters most: markup served to a browser is the whole
	// of stored XSS, and the CSP on the serving path is a second line of
	// defence, not the first.
	const auto result = tasks::accept_attachment("report.html", "<script>alert(document.cookie)</script>");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::disallowed_type);

	SECTION("a case-varied extension is still caught")
	{
		const auto upper = tasks::accept_attachment("report.HTML", "<script>alert(1)</script>");
		REQUIRE_FALSE(upper.has_value());
		CHECK(upper.error() == tasks::attachment_error::disallowed_type);
	}

	SECTION("a double extension is decided by the LAST dot, not the first")
	{
		// "part.step.html" must not be treated as a .step file wearing a
		// decoy prefix: the rightmost extension is the real one.
		const auto smuggled = tasks::accept_attachment("part.step.html", "<script>alert(1)</script>");
		REQUIRE_FALSE(smuggled.has_value());
		CHECK(smuggled.error() == tasks::attachment_error::disallowed_type);
	}
}

TEST_CASE("a case-varied .exe is still refused as disallowed_type", "[attachment]")
{
	const auto result = tasks::accept_attachment("installer.EXE", "MZ\x90\x00 not a real PE");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::disallowed_type);
}

TEST_CASE("a file named .png that is not a PNG is refused as not_an_image", "[attachment]")
{
	// An extension is attacker-chosen. Refused rather than falling through
	// to the allow-list, which would store it as an inert '.png' blob.
	const auto result = tasks::accept_attachment("totally_a_photo.png", "<script>alert(1)</script>");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::not_an_image);
}

TEST_CASE("a real JPEG named .step is treated as an image", "[attachment]")
{
	// Sniff before extension: the bytes are the truth, so it is stripped.
	const auto result = tasks::accept_attachment("not_actually_cad.step", valid_jpeg_with_exif());
	REQUIRE(result.has_value());
	CHECK(result->kind == "jpeg");
	CHECK_FALSE(contains(result->bytes, "GPSLatitude"));
}

TEST_CASE("a file over 8 MB is refused as too_large", "[attachment]")
{
	const std::string huge(tasks::max_attachment_bytes + 1, 'a');
	const auto result = tasks::accept_attachment("notes.txt", huge);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::too_large);
}

TEST_CASE("an empty upload is refused", "[attachment]")
{
	const auto result = tasks::accept_attachment("notes.txt", "");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::empty);
}

TEST_CASE("a filename with path components keeps only its base name", "[attachment]")
{
	SECTION("Unix-style traversal")
	{
		const auto result = tasks::accept_attachment("../../etc/evil.step", "step bytes");
		REQUIRE(result.has_value());
		CHECK(result->display_name == "evil.step");
	}
	SECTION("Windows-style absolute path")
	{
		const auto result = tasks::accept_attachment("C:\\evil\\x.step", "step bytes");
		REQUIRE(result.has_value());
		CHECK(result->display_name == "x.step");
	}
}

TEST_CASE("a filename with no extension is refused as bad_name", "[attachment]")
{
	const auto result = tasks::accept_attachment("README", "plain text notes");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::bad_name);
}

TEST_CASE("a hidden file with an empty stem is refused as bad_name", "[attachment]")
{
	const auto result = tasks::accept_attachment(".step", "step bytes");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::bad_name);
}

TEST_CASE("a filename ending in a bare dot is refused as bad_name", "[attachment]")
{
	const auto result = tasks::accept_attachment("notes.", "plain text notes");
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::bad_name);
}

TEST_CASE("extension matching is case-insensitive", "[attachment]")
{
	// A phone emits IMG_1234.JPG (handled by sniff, not this path); CAD
	// tools emit .STEP.
	const auto result = tasks::accept_attachment("BRACKET.STEP", "step bytes");
	REQUIRE(result.has_value());
	CHECK(result->kind == "step");

	const auto lower = tasks::accept_attachment("bracket.step", "step bytes");
	REQUIRE(lower.has_value());
	CHECK(lower->kind == "step");

	const auto mixed = tasks::accept_attachment("part.Step", "step bytes");
	REQUIRE(mixed.has_value());
	CHECK(mixed->kind == "step");

	const auto refused = tasks::accept_attachment("part.exe", "exe bytes");
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error() == tasks::attachment_error::disallowed_type);
}

TEST_CASE("a WebP attachment is not treated as an image", "[attachment]")
{
	// sniff() recognises WebP for the media library, but an image attachment
	// is a JPEG or a PNG and nothing else. A WebP is judged by the rules for
	// any other file: its name decides, and .webp is not on the allow-list.
	const auto webp = webp_file({{"VP8X", std::string(10, '\0')},
	                             {"VP8 ", "lossy picture data"},
	                             {"EXIF", "GPSLatitude 41.8781"}});
	REQUIRE(media::sniff(webp) == media::image_kind::webp);

	const auto named_webp = tasks::accept_attachment("photo.webp", webp);
	REQUIRE_FALSE(named_webp.has_value());
	CHECK(named_webp.error() == tasks::attachment_error::disallowed_type);

	// Under an allow-listed name it is an inert blob, byte for byte: never
	// stripped, never given an image kind.
	const auto named_txt = tasks::accept_attachment("notes.txt", webp);
	REQUIRE(named_txt.has_value());
	CHECK(named_txt->kind == "txt");
	CHECK(named_txt->bytes == webp);
}

TEST_CASE("an SVG attachment is not treated as an image", "[attachment]")
{
	// The same rule as WebP's: sniff() recognises SVG for the media library,
	// and an attachment is judged by its name instead. An SVG is never
	// cleaned here — .svg is not on the allow-list, and under a name that is,
	// it is stored byte for byte as that kind, never as an image.
	const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\"><metadata>m</metadata>"
	                        "<rect width=\"1\" height=\"1\"/></svg>";
	REQUIRE(media::sniff(svg) == media::image_kind::svg);

	const auto named_svg = tasks::accept_attachment("diagram.svg", svg);
	REQUIRE_FALSE(named_svg.has_value());
	CHECK(named_svg.error() == tasks::attachment_error::disallowed_type);

	const auto named_txt = tasks::accept_attachment("notes.txt", svg);
	REQUIRE(named_txt.has_value());
	CHECK(named_txt->kind == "txt");
	CHECK(named_txt->bytes == svg);
}
