#include <catch2/catch_test_macros.hpp>

#include "media/file_types.hpp"

TEST_CASE("every listed kind is served", "[file_types]")
{
	for(const auto kind: media::file_kinds)
	{
		CHECK(media::is_served_kind(kind));
		CHECK(media::is_file_kind(kind));
	}
	for(const auto kind: media::image_file_kinds)
	{
		CHECK(media::is_served_kind(kind));
		CHECK_FALSE(media::is_file_kind(kind));
	}
	CHECK_FALSE(media::is_served_kind("exe"));
	CHECK_FALSE(media::is_served_kind(""));
}

TEST_CASE("file_kind_for_name reads the last extension", "[file_types]")
{
	CHECK(media::file_kind_for_name("Slip.DOCX") == "docx");
	CHECK(media::file_kind_for_name("a.tar.pdf") == "pdf");
	CHECK_FALSE(media::file_kind_for_name("x.exe").has_value());
	CHECK_FALSE(media::file_kind_for_name("noext").has_value());
	CHECK_FALSE(media::file_kind_for_name("photo.jpg").has_value());
	CHECK_FALSE(media::file_kind_for_name("part.").has_value());
}

TEST_CASE("mime_for_kind", "[file_types]")
{
	CHECK(media::mime_for_kind("docx") == "application/vnd.openxmlformats-officedocument.wordprocessingml.document");
	CHECK(media::mime_for_kind("xlsx") == "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet");
	CHECK(media::mime_for_kind("pptx") ==
	      "application/vnd.openxmlformats-officedocument.presentationml.presentation");
	CHECK(media::mime_for_kind("pdf") == "application/pdf");
	CHECK(media::mime_for_kind("csv") == "text/csv");
	CHECK(media::mime_for_kind("txt") == "text/plain");
	CHECK(media::mime_for_kind("jpeg") == "image/jpeg");
	CHECK(media::mime_for_kind("png") == "image/png");
	CHECK(media::mime_for_kind("webp") == "image/webp");
	CHECK(media::mime_for_kind("svg") == "image/svg+xml");
	CHECK(media::mime_for_kind("step") == "application/octet-stream");
	CHECK(media::mime_for_kind("stl") == "application/octet-stream");
	CHECK(media::mime_for_kind("f3d") == "application/octet-stream");
	CHECK(media::mime_for_kind("zzz") == "application/octet-stream");
}

TEST_CASE("type_label", "[file_types]")
{
	CHECK(media::type_label("pdf") == "PDF");
	CHECK(media::type_label("docx") == "Word");
	CHECK(media::type_label("xlsx") == "Excel");
	CHECK(media::type_label("pptx") == "PowerPoint");
	CHECK(media::type_label("csv") == "CSV");
	CHECK(media::type_label("txt") == "Text");
	CHECK(media::type_label("step") == "STEP");
	CHECK(media::type_label("stl") == "STL");
	CHECK(media::type_label("f3d") == "F3D");
	CHECK(media::type_label("jpeg") == "JPEG");
	CHECK(media::type_label("png") == "PNG");
	CHECK(media::type_label("webp") == "WebP");
	CHECK(media::type_label("svg") == "SVG");
}

TEST_CASE("kind_list names the kinds by their labels, in the list's order", "[file_types]")
{
	CHECK(media::kind_list(media::image_file_kinds, " or ") == "JPEG, PNG, WebP or SVG");
	CHECK(media::kind_list(media::image_file_kinds, ", ") == "JPEG, PNG, WebP, SVG");
	CHECK(media::kind_list(media::file_kinds, " and ") ==
	      "PDF, Word, Excel, PowerPoint, CSV, Text, STEP, STL and F3D");
	// Every kind in file_kinds is named, and only those.
	const auto files = media::kind_list(media::file_kinds, ", ");
	for(const auto k: media::file_kinds)
	{
		INFO(k);
		CHECK(files.find(media::type_label(k)) != std::string::npos);
	}
	CHECK(files.find("JPEG") == std::string::npos);
}

TEST_CASE("is_image_extension is an image kind's extension in any case, jpg included", "[file_types]")
{
	for(const auto k: media::image_file_kinds)
	{
		INFO(k);
		CHECK(media::is_image_extension(k));
	}
	CHECK(media::is_image_extension("jpg"));
	CHECK(media::is_image_extension("JPG"));
	CHECK(media::is_image_extension("Png"));
	CHECK_FALSE(media::is_image_extension("pdf"));
	CHECK_FALSE(media::is_image_extension("gif"));
	CHECK_FALSE(media::is_image_extension(""));
}
