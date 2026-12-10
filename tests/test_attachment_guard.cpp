#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <string>

#include "media/image_shrink.hpp"
#include "media/file_types.hpp"
#include "tasks/attachment_guard.hpp"
#include "text.hpp"
#include "request_limit_guard.hpp"
#include "vips_fixtures.hpp"

namespace
{
	// The board's limit for files that are not images, as the comment thread
	// passes it: 40 MB, the setting's default.
	constexpr std::size_t board_limit = 40u * 1024u * 1024u;

	bool contains(const std::string& haystack, const std::string& needle)
	{
		return haystack.find(needle) != std::string::npos;
	}
} // namespace

TEST_CASE("a JPEG is accepted, shrunk and stripped of metadata", "[attachment]")
{
	const auto input = vips_fixtures::make_jpeg(40, 30);
	REQUIRE(contains(input, std::string("Exif\0\0", 6)));
	const auto result = tasks::accept_attachment("shop_photo.jpg", input, board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "jpeg");
	CHECK(result->display_name == "shop_photo.jpg");
	// A student photographing a part in the shop is uploading the school's
	// GPS coordinates. That is why this exists.
	CHECK_FALSE(contains(result->bytes, std::string("Exif\0\0", 6)));
	CHECK(result->notes.empty());
}

TEST_CASE("a PNG is accepted as png", "[attachment]")
{
	const auto result = tasks::accept_attachment("part.png", vips_fixtures::make_png(20, 20), board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "png");
	CHECK(result->display_name == "part.png");
}

TEST_CASE("a WebP is accepted as webp", "[attachment]")
{
	const auto result = tasks::accept_attachment("photo.webp", vips_fixtures::make_webp(20, 20), board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "webp");
	CHECK(media::sniff(result->bytes) == media::image_kind::webp);
}

TEST_CASE("an SVG is accepted as svg, rebuilt by the cleaner, its notes handed back", "[attachment]")
{
	const std::string svg = "<svg xmlns=\"http://www.w3.org/2000/svg\" xmlns:xlink=\"http://www.w3.org/1999/xlink\" "
	                        "width=\"10\" height=\"10\"><metadata>m</metadata>"
	                        "<image width=\"1\" height=\"1\" xlink:href=\"data:image/png;base64,AAAA\"/>"
	                        "<rect width=\"1\" height=\"1\"/></svg>";
	const auto        result = tasks::accept_attachment("diagram.svg", svg, board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "svg");
	CHECK_FALSE(contains(result->bytes, "<metadata"));
	CHECK_FALSE(contains(result->bytes, "<image"));
	CHECK(contains(result->bytes, "<rect"));
	// What the site's uploads say, through the same function.
	CHECK(media::notes_sentence(result->notes) == "Removed from the SVG: an embedded picture.");
}

TEST_CASE("an SVG with <script> is cleaned or refused, as clean_svg decides", "[attachment]")
{
	// Review Focus 3: the attachment takes the site's verdict, whatever it is.
	const std::string svg    = "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\" height=\"10\">"
	                           "<script>alert(document.cookie)</script><rect width=\"1\" height=\"1\"/></svg>";
	const auto        site   = media::prepare_upload(svg);
	const auto        result = tasks::accept_attachment("evil.svg", svg, board_limit);
	if(site.error.empty())
	{
		REQUIRE(result.has_value());
		CHECK(result->bytes == site.bytes);
		CHECK_FALSE(contains(result->bytes, "<script"));
		CHECK(result->notes == site.notes);
	}
	else
	{
		REQUIRE_FALSE(result.has_value());
		CHECK(result.error() == tasks::attachment_error::image_refused);
		// The site's own sentence, naming the rule.
		CHECK(result.error().sentence == site.error);
		CHECK(contains(result.error().sentence, "script"));
	}
}

TEST_CASE("a 30 MB JPEG is accepted and stored at no more than 8 MB", "[attachment]")
{
	// Review Focus 3: a phone's full-resolution photograph, far over the
	// board limit for other files, is shrunk as the site's uploads are.
	const auto input = vips_fixtures::phone_jpeg(30u * 1024u * 1024u);
	REQUIRE(input.size() == 30u * 1024u * 1024u);
	const auto result = tasks::accept_attachment("IMG_1234.JPG", input, 1u * 1024u * 1024u);
	REQUIRE(result.has_value());
	CHECK(result->kind == "jpeg");
	CHECK(result->bytes.size() <= media::max_upload_bytes);
	CHECK(vips_fixtures::width_of(result->bytes) == media::shrink_long_side);
}

TEST_CASE("a 41 MB JPEG is refused", "[attachment]")
{
	std::string input = vips_fixtures::make_jpeg(20, 20);
	input.resize(41u * 1024u * 1024u, 'x');
	REQUIRE(media::sniff(input) == media::image_kind::jpeg);
	// Even under a board limit that would take it as a file.
	const auto result = tasks::accept_attachment("huge.jpg", input, 48u * 1024u * 1024u);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::too_large);
	CHECK(result.error().sentence == "That file is larger than 40 MB. Nothing was uploaded.");
}

TEST_CASE("a STEP of the limit + 1 byte is refused as too_large", "[attachment]")
{
	// Review Focus 3.
	const std::size_t limit  = 5u * 1024u * 1024u;
	const auto        result = tasks::accept_attachment("bracket.step", std::string(limit + 1, 's'), limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::too_large);
	// The board's sentence is the comment thread's to write: it knows the limit.
	CHECK(result.error().sentence.empty());
}

TEST_CASE("a STEP at the limit is accepted", "[attachment]")
{
	const std::size_t limit = 5u * 1024u * 1024u;
	const std::string bytes(limit, 's');
	const auto        result = tasks::accept_attachment("bracket.step", bytes, limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "step");
	CHECK(result->bytes == bytes);
}

TEST_CASE("the ceiling is max-request-size less 2 MB, and the template still says 51200 KB", "[attachment]")
{
	CHECK(tasks::attachment_ceiling_mb_for(51200LL * 1024) == 48);
	CHECK(tasks::attachment_ceiling_mb_for(10240LL * 1024) == 8);
	// Never below 1: the setting's own floor.
	CHECK(tasks::attachment_ceiling_mb_for(1024LL * 1024) == 1);
	CHECK(tasks::attachment_ceiling_mb_for(0) == 1);

	// The default until the running server's value is noted is the
	// template's, so the two must agree.
	const auto config = text::read_file(std::filesystem::path{NTR_SOURCE_DIR} / "wt_config.template.xml");
	REQUIRE(config.has_value());
	CHECK(contains(*config,
	               "<max-request-size>" + std::to_string(media::template_max_request_kb) + "</max-request-size>"));

	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(20480LL * 1024);
	CHECK(tasks::attachment_ceiling_mb() == 18);
	media::set_max_request_bytes(media::template_max_request_kb * 1024LL);
	CHECK(tasks::attachment_ceiling_mb() == 48);
}

TEST_CASE("a .step file is accepted by extension and passes through byte for byte", "[attachment]")
{
	const std::string bytes  = "ISO-10303-21;\nHEADER;\nENDSEC;\nDATA;\nENDSEC;\nEND-ISO-10303-21;\n";
	const auto        result = tasks::accept_attachment("bracket.step", bytes, board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "step");
	CHECK(result->bytes == bytes);
	CHECK(result->display_name == "bracket.step");
}

TEST_CASE("a .pdf, .stl, .f3d, .csv and .txt are each accepted", "[attachment]")
{
	SECTION("pdf")
	{
		const auto result = tasks::accept_attachment("drawing.pdf", "%PDF-1.4 not a real pdf", board_limit);
		REQUIRE(result.has_value());
		CHECK(result->kind == "pdf");
	}
	SECTION("stl")
	{
		const auto result = tasks::accept_attachment("part.stl", "solid part\nendsolid part\n", board_limit);
		REQUIRE(result.has_value());
		CHECK(result->kind == "stl");
	}
	SECTION("f3d")
	{
		const auto result = tasks::accept_attachment("assembly.f3d", "fusion360 archive bytes", board_limit);
		REQUIRE(result.has_value());
		CHECK(result->kind == "f3d");
	}
	SECTION("csv")
	{
		const auto result = tasks::accept_attachment("scores.csv", "match,score\n1,42\n", board_limit);
		REQUIRE(result.has_value());
		CHECK(result->kind == "csv");
	}
	SECTION("Word, Excel and PowerPoint")
	{
		for(const char* name: {"plan.docx", "budget.XLSX", "deck.pptx"})
		{
			const auto result = tasks::accept_attachment(name, "PK\x03\x04 office bytes", board_limit);
			REQUIRE(result.has_value());
			CHECK(result->kind == media::file_kind_for_name(name));
		}
		const auto docx = tasks::accept_attachment("plan.docx", "PK\x03\x04 office bytes", board_limit);
		CHECK(docx->kind == "docx");
	}
	SECTION("txt")
	{
		const auto result = tasks::accept_attachment("notes.txt", "wire the drivetrain before Thursday", board_limit);
		REQUIRE(result.has_value());
		CHECK(result->kind == "txt");
	}
}

TEST_CASE("a .exe is refused as disallowed_type", "[attachment]")
{
	const auto result = tasks::accept_attachment("installer.exe", "MZ\x90\x00 not a real PE", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::disallowed_type);
}

TEST_CASE("a .html is refused as disallowed_type", "[attachment]")
{
	// The case that matters most: markup served to a browser is the whole
	// of stored XSS, and the CSP on the serving path is a second line of
	// defence, not the first.
	const auto result =
	  tasks::accept_attachment("report.html", "<script>alert(document.cookie)</script>", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::disallowed_type);

	SECTION("a case-varied extension is still caught")
	{
		const auto upper = tasks::accept_attachment("report.HTML", "<script>alert(1)</script>", board_limit);
		REQUIRE_FALSE(upper.has_value());
		CHECK(upper.error() == tasks::attachment_error::disallowed_type);
	}

	SECTION("a double extension is decided by the LAST dot, not the first")
	{
		// "part.step.html" must not be treated as a .step file wearing a
		// decoy prefix: the rightmost extension is the real one.
		const auto smuggled = tasks::accept_attachment("part.step.html", "<script>alert(1)</script>", board_limit);
		REQUIRE_FALSE(smuggled.has_value());
		CHECK(smuggled.error() == tasks::attachment_error::disallowed_type);
	}
}

TEST_CASE("a case-varied .exe is still refused as disallowed_type", "[attachment]")
{
	const auto result = tasks::accept_attachment("installer.EXE", "MZ\x90\x00 not a real PE", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::disallowed_type);
}

TEST_CASE("a file named .png that is not a PNG is refused as not_an_image", "[attachment]")
{
	// An extension is attacker-chosen. Refused rather than falling through
	// to the allow-list, which would store it as an inert '.png' blob.
	const auto result = tasks::accept_attachment("totally_a_photo.png", "<script>alert(1)</script>", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::not_an_image);
}

TEST_CASE("a real JPEG named .step is treated as an image", "[attachment]")
{
	// Sniff before extension: the bytes are the truth, so it is stripped.
	const auto result =
	  tasks::accept_attachment("not_actually_cad.step", vips_fixtures::make_jpeg(20, 20), board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "jpeg");
}

TEST_CASE("an empty upload is refused", "[attachment]")
{
	const auto result = tasks::accept_attachment("notes.txt", "", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::empty);
}

TEST_CASE("a filename with path components keeps only its base name", "[attachment]")
{
	SECTION("Unix-style traversal")
	{
		const auto result = tasks::accept_attachment("../../etc/evil.step", "step bytes", board_limit);
		REQUIRE(result.has_value());
		CHECK(result->display_name == "evil.step");
	}
	SECTION("Windows-style absolute path")
	{
		const auto result = tasks::accept_attachment("C:\\evil\\x.step", "step bytes", board_limit);
		REQUIRE(result.has_value());
		CHECK(result->display_name == "x.step");
	}
}

TEST_CASE("a filename with no extension is refused as bad_name", "[attachment]")
{
	const auto result = tasks::accept_attachment("README", "plain text notes", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::bad_name);
}

TEST_CASE("a hidden file with an empty stem is refused as bad_name", "[attachment]")
{
	const auto result = tasks::accept_attachment(".step", "step bytes", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::bad_name);
}

TEST_CASE("a filename ending in a bare dot is refused as bad_name", "[attachment]")
{
	const auto result = tasks::accept_attachment("notes.", "plain text notes", board_limit);
	REQUIRE_FALSE(result.has_value());
	CHECK(result.error() == tasks::attachment_error::bad_name);
}

TEST_CASE("extension matching is case-insensitive", "[attachment]")
{
	// A phone emits IMG_1234.JPG (handled by sniff, not this path); CAD
	// tools emit .STEP.
	const auto result = tasks::accept_attachment("BRACKET.STEP", "step bytes", board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "step");

	const auto lower = tasks::accept_attachment("bracket.step", "step bytes", board_limit);
	REQUIRE(lower.has_value());
	CHECK(lower->kind == "step");

	const auto mixed = tasks::accept_attachment("part.Step", "step bytes", board_limit);
	REQUIRE(mixed.has_value());
	CHECK(mixed->kind == "step");

	const auto refused = tasks::accept_attachment("part.exe", "exe bytes", board_limit);
	REQUIRE_FALSE(refused.has_value());
	CHECK(refused.error() == tasks::attachment_error::disallowed_type);
}

TEST_CASE("a file named .webp or .svg that is not one is refused as not_an_image", "[attachment]")
{
	// The rule .png and .jpg already had: an image extension the bytes do
	// not bear out is never stored as an inert blob under a name that lies.
	const auto webp = tasks::accept_attachment("photo.webp", "plain text", board_limit);
	REQUIRE_FALSE(webp.has_value());
	CHECK(webp.error() == tasks::attachment_error::not_an_image);

	const auto svg = tasks::accept_attachment("diagram.svg", "<html><script>alert(1)</script></html>", board_limit);
	REQUIRE_FALSE(svg.has_value());
	CHECK(svg.error() == tasks::attachment_error::not_an_image);
}

TEST_CASE("an image under an allow-listed name is still an image", "[attachment]")
{
	// Sniff before extension: an SVG called notes.txt is cleaned and stored
	// as an SVG, never as text a browser might be talked into rendering.
	const std::string svg    = "<svg xmlns=\"http://www.w3.org/2000/svg\"><metadata>m</metadata>"
	                           "<rect width=\"1\" height=\"1\"/></svg>";
	const auto        result = tasks::accept_attachment("notes.txt", svg, board_limit);
	REQUIRE(result.has_value());
	CHECK(result->kind == "svg");
	CHECK_FALSE(contains(result->bytes, "<metadata"));
}
