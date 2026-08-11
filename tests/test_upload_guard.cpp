#include <catch2/catch_test_macros.hpp>
#include <string>

#include "media/upload_guard.hpp"

namespace
{
	// The smallest byte sequences that carry each format's signature. Nothing
	// in sniff() looks past them.
	const std::string png_magic{"\x89PNG\r\n\x1a\n", 8};
	const std::string jpeg_magic{"\xFF\xD8\xFF\xE0", 4};
} // namespace

TEST_CASE("type is decided by magic bytes, never by extension", "[upload_guard]")
{
	CHECK(media::sniff(png_magic) == media::image_kind::png);
	CHECK(media::sniff(jpeg_magic) == media::image_kind::jpeg);

	// The case this exists for: a .png that is not a PNG. An extension is
	// attacker-chosen and a browser will happily be told a file is an image
	// when it is a script.
	CHECK_FALSE(media::sniff("GIF89a...").has_value());
	CHECK_FALSE(media::sniff("<?php echo 1; ?>").has_value());
	CHECK_FALSE(media::sniff("<svg xmlns=\"http://www.w3.org/2000/svg\"></svg>").has_value());
	CHECK_FALSE(media::sniff("").has_value());

	// Truncated signatures. A file shorter than the signature must not read
	// past its end.
	CHECK_FALSE(media::sniff(png_magic.substr(0, 4)).has_value());
	CHECK_FALSE(media::sniff(jpeg_magic.substr(0, 2)).has_value());
}

TEST_CASE("a JPEG is recognised whatever APPn marker follows the signature", "[upload_guard]")
{
	// JFIF is APP0, Exif is APP1, and a phone may emit either. Matching the
	// full four bytes of one of them would reject the other.
	CHECK(media::sniff(std::string{"\xFF\xD8\xFF\xE1", 4}) == media::image_kind::jpeg);
	CHECK(media::sniff(std::string{"\xFF\xD8\xFF\xDB", 4}) == media::image_kind::jpeg);
}

TEST_CASE("the generated filename comes from the asset key, never from the client", "[upload_guard]")
{
	// A client-supplied filename is attacker-controlled and lands on a
	// filesystem. Deriving it from the asset key means no upload can name a
	// path, and no upload can name a person: an operator's phone calls a photo
	// IMG_1234.JPG, but a parent's phone might not.
	CHECK(media::filename_for("robot.tim.hero", media::image_kind::png) == "robot-tim-hero.png");
	CHECK(media::filename_for("media.2025.1", media::image_kind::jpeg) == "media-2025-1.jpg");

	// Traversal and separators cannot survive slugification.
	CHECK(media::filename_for("../../etc/passwd", media::image_kind::png) == "etc-passwd.png");
	CHECK(media::filename_for("a key with spaces", media::image_kind::jpeg) == "a-key-with-spaces.jpg");
}

TEST_CASE("a key that slugifies to an empty stem is refused, not turned into a bare extension",
          "[upload_guard]")
{
	// An asset key that is empty or entirely punctuation must not produce
	// ".png" — a hidden file with no name on disk is not a filename, and
	// nothing downstream should have to notice that on its own.
	CHECK_FALSE(media::filename_for("", media::image_kind::png).has_value());
	CHECK_FALSE(media::filename_for("...", media::image_kind::png).has_value());
	CHECK_FALSE(media::filename_for("!!!///???", media::image_kind::jpeg).has_value());
}

TEST_CASE("distinct asset keys can slugify to the same filename", "[upload_guard]")
{
	// Pinning the collision this function documents but cannot itself
	// prevent: it has no view of the manifest, so it cannot tell these two
	// keys apart. The caller (Task 13) is responsible for checking the
	// generated path is not already claimed by a DIFFERENT asset key before
	// writing — otherwise the second upload silently overwrites the first's
	// image on disk, and an unrelated manifest entry starts rendering
	// someone else's photograph.
	const auto first = media::filename_for("robot.tim.hero", media::image_kind::png);
	const auto second = media::filename_for("robot!tim@hero", media::image_kind::png);
	REQUIRE(first.has_value());
	REQUIRE(second.has_value());
	CHECK(*first == *second);
}

TEST_CASE("the size cap is a real number and smaller than what Wt will spool", "[upload_guard]")
{
	// 8 MB: comfortably above a full-resolution phone photograph and well
	// below the 10 MB max-request-size in wt_config.template.xml, so the
	// guard's refusal — which can explain itself — is what a coach hits first,
	// not Wt's, which cannot.
	CHECK(media::max_upload_bytes == 8u * 1024u * 1024u);
}
