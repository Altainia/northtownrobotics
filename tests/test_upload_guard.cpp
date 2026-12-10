#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "media/upload_guard.hpp"
#include "png_fixtures.hpp"
#include "webp_fixtures.hpp"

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

TEST_CASE("a key that slugifies to an empty stem is refused, not turned into a bare extension", "[upload_guard]")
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
	const auto first  = media::filename_for("robot.tim.hero", media::image_kind::png);
	const auto second = media::filename_for("robot!tim@hero", media::image_kind::png);
	REQUIRE(first.has_value());
	REQUIRE(second.has_value());
	CHECK(*first == *second);
}

TEST_CASE("the size cap is a real number and smaller than what Wt will spool", "[upload_guard]")
{
	// 8 MB: comfortably above a full-resolution phone photograph and well
	// below the 50 MB max-request-size in wt_config.template.xml, so the
	// guard's refusal — which can explain itself — is what a coach hits first,
	// not Wt's, which cannot.
	CHECK(media::max_upload_bytes == 8u * 1024u * 1024u);
}

namespace
{
	// A JPEG assembled from named segments, so a case can say what it is
	// building rather than carry an opaque blob.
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
} // namespace

TEST_CASE("stripping a JPEG drops every APPn and keeps the image", "[upload_guard][jpeg]")
{
	jpeg_builder builder;
	// APP1 carrying an Exif block with something that looks exactly like what
	// a phone puts there. This is the payload the whole feature exists for.
	builder.segment(0xE1, std::string{"Exif\0\0", 6} + "GPSLatitude 41.8781 GPSLongitude -87.6298");
	builder.segment(0xE0, std::string{"JFIF\0", 5} + "\x01\x01\x00\x00\x01\x00\x01\x00\x00");
	builder.segment(0xFE, "A comment naming the photographer");
	builder.segment(0xDB, std::string(64, '\x10')); // DQT
	builder.segment(0xC0, std::string(15, '\x08')); // SOF0
	builder.segment(0xC4, std::string(20, '\x00')); // DHT
	builder.scan("entropy coded scan data");

	const auto result = media::strip_jpeg(builder.bytes);
	REQUIRE(result.error.empty());

	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
	CHECK_FALSE(contains(result.bytes, "GPSLongitude"));
	CHECK_FALSE(contains(result.bytes, "Exif"));
	CHECK_FALSE(contains(result.bytes, "JFIF"));
	CHECK_FALSE(contains(result.bytes, "A comment naming the photographer"));

	// And the image survives: signature, quantisation, frame, Huffman, scan.
	CHECK(result.bytes.substr(0, 2) == std::string{"\xFF\xD8", 2});
	CHECK(contains(result.bytes, std::string{"\xFF\xDB", 2}));
	CHECK(contains(result.bytes, std::string{"\xFF\xC0", 2}));
	CHECK(contains(result.bytes, std::string{"\xFF\xC4", 2}));
	CHECK(contains(result.bytes, "entropy coded scan data"));
	CHECK(result.bytes.substr(result.bytes.size() - 2) == std::string{"\xFF\xD9", 2});
	// Strictly smaller: something was actually removed.
	CHECK(result.bytes.size() < builder.bytes.size());
}

TEST_CASE("the Adobe APP14 colour transform survives stripping, rebuilt", "[upload_guard][jpeg]")
{
	// A browser decides from APP14 that four components are (inverted)
	// CMYK or YCCK; without it a Photoshop CMYK logo decodes with garbled
	// colours (review #14). The segment is rebuilt from its transform byte
	// alone, so nothing else in it is carried.
	jpeg_builder builder;
	builder.segment(0xEE, std::string{"Adobe\x00\x65\x12\x34\x56\x78\x02", 12});
	builder.segment(0xDB, std::string(64, '\x10'));
	builder.segment(0xC0, std::string(15, '\x08'));
	builder.segment(0xC4, std::string(20, '\x00'));
	builder.scan("entropy coded scan data");

	const auto result = media::strip_jpeg(builder.bytes);
	REQUIRE(result.error.empty());
	CHECK(contains(result.bytes, std::string{"\xFF\xEE\x00\x0E"
	                                         "Adobe\x00\x64\x00\x00\x00\x00\x02",
	                                         16}));
	CHECK_FALSE(contains(result.bytes, std::string{"\x12\x34\x56\x78", 4}));

	SECTION("an APP14 that is not Adobe's, or too short, is dropped")
	{
		for(const auto& payload: {std::string{"Other\x00\x64\x00\x00\x00\x00\x02", 12}, std::string{"Adobe\x00", 6}})
		{
			jpeg_builder other;
			other.segment(0xEE, payload);
			other.segment(0xDB, std::string(64, '\x10'));
			other.segment(0xC0, std::string(15, '\x08'));
			other.scan("entropy coded scan data");
			const auto stripped = media::strip_jpeg(other.bytes);
			REQUIRE(stripped.error.empty());
			CHECK_FALSE(contains(stripped.bytes, std::string{"\xFF\xEE", 2}));
		}
	}
}

TEST_CASE("a restart interval survives stripping", "[upload_guard][jpeg]")
{
	// DRI is not in the spec's illustrative keep-list, but a JPEG using restart
	// intervals does not decode without it — so it is image-critical by the
	// rule the spec states rather than an addition to it.
	jpeg_builder builder;
	builder.segment(0xDB, std::string(64, '\x10'));
	builder.segment(0xDD, std::string{"\x00\x10", 2}); // DRI
	builder.segment(0xC0, std::string(15, '\x08'));
	builder.segment(0xC4, std::string(20, '\x00'));
	builder.scan("scan");

	const auto result = media::strip_jpeg(builder.bytes);
	REQUIRE(result.error.empty());
	CHECK(contains(result.bytes, std::string{"\xFF\xDD", 2}));
}

TEST_CASE("stripping refuses malformed and adversarial JPEGs", "[upload_guard][jpeg]")
{
	jpeg_builder valid;
	valid.segment(0xDB, std::string(64, '\x10'));
	valid.segment(0xC0, std::string(15, '\x08'));
	valid.segment(0xC4, std::string(20, '\x00'));
	valid.scan("scan");

	SECTION("truncated at every length")
	{
		// Every prefix of a valid file. Each must be refused or accepted
		// without reading past the buffer — never crash, never hang. This is
		// the case that catches an off-by-one in a length field, which is the
		// classic way a hand-rolled parser of untrusted binary goes wrong.
		//
		// Deliberately NOT std::string_view{valid.bytes}.substr(0, length):
		// that keeps the full 127-byte buffer alive behind every prefix, so a
		// one-byte overread past `length` reads valid data that is still
		// there — neither ASan nor libstdc++'s bounds assertions see anything
		// wrong. Instead each prefix is copied into its own heap allocation
		// sized exactly to its length, so a one-byte overread lands past a
		// real heap boundary and ASan reports heap-buffer-overflow on it —
		// this holds even for the 1-15 byte prefixes that would otherwise
		// live entirely inside a std::string's small-string buffer.
		for(std::size_t length = 1; length < valid.bytes.size(); ++length)
		{
			const std::vector<char> buffer(valid.bytes.begin(), valid.bytes.begin() + static_cast<long>(length));
			const auto              result = media::strip_jpeg(std::string_view{buffer.data(), buffer.size()});
			// No assertion on which answer: a prefix ending exactly at EOI is
			// legitimately complete. The assertion is that this loop returns.
			(void)result;
		}
		SUCCEED("no truncation read past the buffer");
	}

	SECTION("a file cut in the middle of its scan data is incomplete, not malformed")
	{
		// Everything up to two bytes into "scan": no EOI ever comes.
		const auto cut    = valid.bytes.substr(0, valid.bytes.size() - 4);
		const auto result = media::strip_jpeg(cut);
		CHECK(result.error == "That JPEG is incomplete and was not uploaded.");
		CHECK(result.bytes.empty());
	}

	SECTION("a segment length that runs past the end of the file")
	{
		// The attack: a length field claiming more bytes than exist. A parser
		// that trusts it reads whatever is after the buffer.
		std::string hostile{"\xFF\xD8", 2};
		hostile += std::string{"\xFF\xE1", 2};
		hostile += std::string{"\xFF\xFF", 2}; // claims 65535 bytes
		hostile += "short";
		const auto result = media::strip_jpeg(hostile);
		CHECK_FALSE(result.error.empty());
	}

	SECTION("a segment payload that ends in FF D9 is not mistaken for a real EOI")
	{
		// The completeness check used to infer "we saw EOI" from the last two
		// bytes of the re-emitted output, which can be attacker-controlled
		// segment payload rather than an actual marker the parser walked
		// past. This is an SOS segment whose declared length reaches exactly
		// to EOF and whose last two payload bytes happen to be FF D9 — there
		// is no real EOI marker anywhere in this file, and no scan data
		// either, since the "payload" IS the length field plus two bytes
		// that only look like EOI.
		std::string spoofed{"\xFF\xD8", 2};
		spoofed += std::string{"\xFF\xDA\x00\x04\xFF\xD9", 6};
		const auto result = media::strip_jpeg(spoofed);
		CHECK_FALSE(result.error.empty());
	}

	SECTION("a segment length below the two bytes it counts itself")
	{
		std::string hostile{"\xFF\xD8", 2};
		hostile += std::string{"\xFF\xE1\x00\x01", 4}; // length 1: impossible
		hostile += "data";
		const auto result = media::strip_jpeg(hostile);
		CHECK_FALSE(result.error.empty());

		// The APP1 fixture above takes the fall-through path, where the very
		// next iteration's "at(pos) != 0xFF" marker check happens to catch a
		// too-small length as a side effect (its high byte is always 0x00,
		// which is never 0xFF). The SOS branch has no such safety net: it
		// commits to saw_scan and `continue`s immediately, before any
		// next-iteration marker check runs, so an impossible length there is
		// caught only by the length<2 guard itself. SOI, then FF DA with a
		// declared length of 0 — impossible, since the length field must
		// count at least its own 2 bytes — then plausible entropy data, then
		// a real EOI.
		std::string sos_hostile{"\xFF\xD8", 2};
		sos_hostile += std::string{"\xFF\xDA\x00\x00", 4}; // length 0: impossible
		sos_hostile += "entropy data here";
		sos_hostile += std::string{"\xFF\xD9", 2};
		const auto sos_result = media::strip_jpeg(sos_hostile);
		CHECK_FALSE(sos_result.error.empty());
	}

	SECTION("no scan at all")
	{
		// Deliberately NOT a bare 2-byte "\xFF\xD8": that is refused by
		// sniff() for being too short to carry a signature at all (it needs
		// 4 bytes), which exercises nothing about scan detection. This
		// builds a JPEG with a valid signature and well-formed header
		// segments — DQT, SOF0, DHT, all present and correct — but goes
		// straight to EOI without ever emitting SOS, so the only thing that
		// can refuse it is the check that no scan was seen.
		jpeg_builder builder;
		builder.segment(0xDB, std::string(64, '\x10'));
		builder.segment(0xC0, std::string(15, '\x08'));
		builder.segment(0xC4, std::string(20, '\x00'));
		builder.bytes += std::string{"\xFF\xD9", 2}; // EOI, no SOS beforehand
		const auto result = media::strip_jpeg(builder.bytes);
		// A JPEG with no image data is not an image. Refusing means an upload
		// cannot produce a zero-byte asset that renders as a broken icon.
		CHECK_FALSE(result.error.empty());
	}

	SECTION("a run of padding bytes between segments")
	{
		// 0xFF fill bytes before a marker are legal and real encoders emit
		// them. Refusing a valid image is a bug too.
		std::string padded{"\xFF\xD8", 2};
		padded += std::string(8, '\xFF');
		// Length counts its own 2 bytes plus the 64-byte payload: 66 (0x42),
		// not 0x43 — a payload this short with a length of 67 would claim one
		// byte more than is present, eating the leading 0xFF of the next
		// marker and making a legitimately padded file look malformed.
		padded += std::string{"\xDB\x00\x42", 3} + std::string(64, '\x10');
		padded += std::string{"\xFF\xC0\x00\x11", 4} + std::string(15, '\x08');
		padded += std::string{"\xFF\xC4\x00\x16", 4} + std::string(20, '\x00');
		padded += std::string{"\xFF\xDA\x00\x06", 4} + std::string(4, '\x01');
		padded += "scan";
		padded += std::string{"\xFF\xD9", 2};
		const auto result = media::strip_jpeg(padded);
		CHECK(result.error.empty());
	}

	SECTION("not a JPEG at all")
	{
		CHECK_FALSE(media::strip_jpeg("").error.empty());
		CHECK_FALSE(media::strip_jpeg("plain text").error.empty());
		CHECK_FALSE(media::strip_jpeg(std::string(1000, '\xFF')).error.empty());
	}
}

TEST_CASE("stripping a PNG drops text and Exif chunks and keeps the image", "[upload_guard][png]")
{
	png_builder builder;
	builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	builder.chunk("eXIf", "GPSLatitude 41.8781 GPSLongitude -87.6298");
	builder.chunk("tEXt", std::string{"Software\0Some Phone Camera 12.3", 31});
	builder.chunk("tIME", std::string{"\x07\xE9\x08\x0A\x0C\x00\x00", 7});
	builder.chunk("PLTE", std::string(3, '\x00'));
	builder.chunk("tRNS", std::string(1, '\x00'));
	builder.chunk("IDAT", "compressed image data");
	builder.chunk("IEND", "");

	const auto result = media::strip_png(builder.bytes);
	REQUIRE(result.error.empty());

	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
	CHECK_FALSE(contains(result.bytes, "eXIf"));
	CHECK_FALSE(contains(result.bytes, "Some Phone Camera"));
	CHECK_FALSE(contains(result.bytes, "tEXt"));
	CHECK_FALSE(contains(result.bytes, "tIME"));

	CHECK(result.bytes.substr(0, 8) == std::string{"\x89PNG\r\n\x1a\n", 8});
	CHECK(contains(result.bytes, "IHDR"));
	CHECK(contains(result.bytes, "PLTE"));
	CHECK(contains(result.bytes, "IDAT"));
	CHECK(contains(result.bytes, "compressed image data"));
	CHECK(contains(result.bytes, "IEND"));
	// tRNS carries transparency for palette images, not metadata: dropping it
	// visibly changes the picture, so it is image-critical by the same rule
	// that keeps DRI in a JPEG.
	CHECK(contains(result.bytes, "tRNS"));
	CHECK(result.bytes.size() < builder.bytes.size());
}

TEST_CASE("PNG colour chunks of their fixed size survive stripping", "[upload_guard][png]")
{
	// sRGB, gAMA, cHRM and cICP are numbers that change how the picture
	// looks, with no room for text (review #14). One of the wrong size is
	// malformed and dropped. iCCP (a profile with a free-text name) still goes.
	png_builder builder;
	builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	builder.chunk("sRGB", std::string(1, '\x00'));
	builder.chunk("gAMA", std::string{"\x00\x00\xB1\x8F", 4});
	builder.chunk("cHRM", std::string(32, '\x01'));
	builder.chunk("cICP", std::string{"\x01\x0D\x00\x01", 4});
	builder.chunk("iCCP", std::string{"Some Phone Camera\0\0profile", 26});
	builder.chunk("IDAT", "compressed image data");
	builder.chunk("IEND", "");
	const auto result = media::strip_png(builder.bytes);
	REQUIRE(result.error.empty());
	for(const auto* kept: {"sRGB", "gAMA", "cHRM", "cICP"})
	{
		INFO(kept);
		CHECK(contains(result.bytes, kept));
	}
	CHECK_FALSE(contains(result.bytes, "iCCP"));
	CHECK_FALSE(contains(result.bytes, "Some Phone Camera"));

	png_builder wrong;
	wrong.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	wrong.chunk("gAMA", "a gamma with a sentence in it");
	wrong.chunk("IDAT", "compressed image data");
	wrong.chunk("IEND", "");
	const auto wrong_result = media::strip_png(wrong.bytes);
	REQUIRE(wrong_result.error.empty());
	CHECK_FALSE(contains(wrong_result.bytes, "gAMA"));
}

TEST_CASE("multiple IDAT chunks all survive and stay in order", "[upload_guard][png]")
{
	// Real encoders split image data across many IDATs. Keeping only the first
	// produces a file that decodes to a truncated image rather than failing —
	// the worst kind of wrong.
	png_builder builder;
	builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	builder.chunk("IDAT", "first part ");
	builder.chunk("tEXt", std::string{"Comment\0dropped", 15});
	builder.chunk("IDAT", "second part");
	builder.chunk("IEND", "");

	const auto result = media::strip_png(builder.bytes);
	REQUIRE(result.error.empty());
	CHECK(contains(result.bytes, "first part "));
	CHECK(contains(result.bytes, "second part"));
	CHECK(result.bytes.find("first part ") < result.bytes.find("second part"));
	CHECK_FALSE(contains(result.bytes, "dropped"));
}

TEST_CASE("stripping refuses malformed and adversarial PNGs", "[upload_guard][png]")
{
	png_builder valid;
	valid.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	valid.chunk("IDAT", "compressed image data");
	valid.chunk("IEND", "");

	SECTION("truncated at every length")
	{
		// Every prefix short of the whole file is incomplete, so every one
		// must be refused — unlike JPEG, where a prefix ending at EOI is
		// legitimately complete.
		//
		// Deliberately NOT std::string_view{valid.bytes}.substr(0, length):
		// that keeps the full buffer alive behind every prefix, so a
		// one-byte overread past `length` reads valid data that is still
		// there — neither ASan nor libstdc++'s bounds assertions see
		// anything wrong. Each prefix is instead copied into its own heap
		// allocation sized exactly to its length, so an overread lands past
		// a real heap boundary.
		for(std::size_t length = 1; length < valid.bytes.size(); ++length)
		{
			const std::vector<char> buffer(valid.bytes.begin(), valid.bytes.begin() + static_cast<long>(length));
			const auto              result = media::strip_png(std::string_view{buffer.data(), buffer.size()});
			CHECK_FALSE(result.error.empty());
		}
	}

	SECTION("a chunk length claiming more than the file holds")
	{
		std::string hostile{"\x89PNG\r\n\x1a\n", 8};
		hostile += be32(0xFFFFFFF0u) + "IDAT" + "short";
		CHECK_FALSE(media::strip_png(hostile).error.empty());
	}

	SECTION("a chunk whose CRC does not match its contents")
	{
		std::string corrupt{"\x89PNG\r\n\x1a\n", 8};
		corrupt += png_chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		// A valid IDAT whose data is then altered, leaving the CRC stale.
		auto idat             = png_chunk("IDAT", "compressed image data");
		idat[idat.size() - 5] = static_cast<char>(idat[idat.size() - 5] ^ 0xFF);
		corrupt += idat;
		corrupt += png_chunk("IEND", "");
		// Verified, not recomputed. Copying a chunk with a stale CRC would
		// produce a file every decoder rejects, discovered by a visitor
		// rather than at upload.
		CHECK_FALSE(media::strip_png(corrupt).error.empty());
	}

	SECTION("no IHDR")
	{
		std::string headerless{"\x89PNG\r\n\x1a\n", 8};
		headerless += png_chunk("IDAT", "data");
		headerless += png_chunk("IEND", "");
		CHECK_FALSE(media::strip_png(headerless).error.empty());
	}

	SECTION("no IDAT")
	{
		std::string imageless{"\x89PNG\r\n\x1a\n", 8};
		imageless += png_chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		imageless += png_chunk("IEND", "");
		CHECK_FALSE(media::strip_png(imageless).error.empty());
	}

	SECTION("trailing bytes after IEND")
	{
		// A favourite place to hide a payload. Dropped with everything else,
		// and the file is still accepted, because the image itself is intact.
		auto padded = valid.bytes;
		padded += "a hidden appendix";
		const auto result = media::strip_png(padded);
		REQUIRE(result.error.empty());
		CHECK_FALSE(contains(result.bytes, "a hidden appendix"));
	}

	SECTION("not a PNG at all")
	{
		CHECK_FALSE(media::strip_png("").error.empty());
		CHECK_FALSE(media::strip_png("plain text").error.empty());
		CHECK_FALSE(media::strip_png(std::string(1000, '\x00')).error.empty());
	}
}

TEST_CASE("strip_png is safe to call from several threads at once", "[upload_guard][png][concurrency]")
{
	// Wt serves sessions from a thread pool: two coaches uploading at the same
	// moment is the ordinary case, not an edge case. crc32_png's lazily-built
	// table used to be a non-atomic `static bool built` guarding a
	// `static uint32_t table[256]` — a thread could observe `built == true`
	// against a table another thread had only partially written, compute a
	// wrong CRC from it, and refuse a perfectly good photograph as "damaged".
	// That race is invisible single-threaded; it needs several threads
	// hammering strip_png on a shared, valid PNG at once, under TSan, to be
	// caught at all.
	png_builder builder;
	builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
	builder.chunk("IDAT", "compressed image data");
	builder.chunk("IEND", "");

	constexpr int            thread_count = 8;
	std::vector<std::thread> threads;
	std::vector<int>         succeeded(thread_count, 0);
	for(int i = 0; i < thread_count; ++i)
	{
		threads.emplace_back([&builder, &succeeded, i] {
			const auto result                      = media::strip_png(builder.bytes);
			succeeded[static_cast<std::size_t>(i)] = result.error.empty() ? 1 : 0;
		});
	}
	for(auto& t: threads)
	{
		t.join();
	}
	for(const int result_ok: succeeded)
	{
		CHECK(result_ok == 1);
	}
}

TEST_CASE("strip_metadata sniffs, then dispatches, and refuses whatever is no image it knows",
          "[upload_guard][dispatch]")
{
	SECTION("a PNG routes to strip_png")
	{
		png_builder builder;
		builder.chunk("IHDR", std::string{"\x00\x00\x00\x01\x00\x00\x00\x01\x08\x06\x00\x00\x00", 13});
		builder.chunk("eXIf", "GPSLatitude 41.8781 GPSLongitude -87.6298");
		builder.chunk("IDAT", "compressed image data");
		builder.chunk("IEND", "");

		const auto result = media::strip_metadata(builder.bytes);
		REQUIRE(result.error.empty());
		CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
		CHECK(result.bytes.substr(0, 8) == std::string{"\x89PNG\r\n\x1a\n", 8});
	}

	SECTION("a JPEG routes to strip_jpeg")
	{
		jpeg_builder builder;
		builder.segment(0xE1, std::string{"Exif\0\0", 6} + "GPSLatitude 41.8781 GPSLongitude -87.6298");
		builder.segment(0xDB, std::string(64, '\x10'));
		builder.segment(0xC0, std::string(15, '\x08'));
		builder.segment(0xC4, std::string(20, '\x00'));
		builder.scan("entropy coded scan data");

		const auto result = media::strip_metadata(builder.bytes);
		REQUIRE(result.error.empty());
		CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
		CHECK(result.bytes.substr(0, 2) == std::string{"\xFF\xD8", 2});
	}

	// Each of these is refused with the message naming the rule: the contents
	// decide the type, never the name it was given.
	SECTION("HTML is refused, even with an SVG inside it")
	{
		const auto result = media::strip_metadata("<!DOCTYPE html><html><svg xmlns=\"http://www.w3.org/2000/svg\"/>");
		CHECK(result.error == "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide "
		                      "this — the contents do.");
	}

	SECTION("a GIF is refused")
	{
		const auto result = media::strip_metadata("GIF89a...");
		CHECK_FALSE(result.error.empty());
		CHECK(contains(result.error, "does not decide this"));
	}

	SECTION("plain text is refused")
	{
		const auto result = media::strip_metadata("plain text");
		CHECK_FALSE(result.error.empty());
		CHECK(contains(result.error, "does not decide this"));
	}

	SECTION("empty input is refused")
	{
		const auto result = media::strip_metadata("");
		CHECK_FALSE(result.error.empty());
		CHECK(contains(result.error, "does not decide this"));
	}
}

// ── WebP ────────────────────────────────────────────────────────────────────

namespace
{
	// VP8X flag bits (byte 0 of its payload): ICC 5, alpha 4, EXIF 3, XMP 2,
	// animation 1.
	constexpr unsigned char vp8x_icc       = 0x20;
	constexpr unsigned char vp8x_alpha     = 0x10;
	constexpr unsigned char vp8x_exif      = 0x08;
	constexpr unsigned char vp8x_xmp       = 0x04;
	constexpr unsigned char vp8x_animation = 0x02;

	// Byte 0 of the VP8X payload, which a well-formed output carries first.
	unsigned char vp8x_flags_of(const std::string& webp)
	{
		return static_cast<unsigned char>(webp[20]);
	}

	// A refusal both says why and hands back nothing that could be stored.
	bool refused(const media::strip_result& result)
	{
		return !result.error.empty() && result.bytes.empty();
	}
} // namespace

TEST_CASE("WebP is recognised by RIFF….WEBP", "[upload_guard][webp]")
{
	const auto lossy = webp_file({{"VP8 ", "lossy picture data"}});
	CHECK(media::sniff(lossy) == media::image_kind::webp);

	// RIFF is a container: a WAVE file has the same first four bytes, and is
	// not a picture.
	CHECK_FALSE(media::sniff("RIFF" + le32(4) + "WAVE").has_value());
	// Shorter than the twelve bytes the rule reads must not read past its end.
	CHECK_FALSE(media::sniff(lossy.substr(0, 11)).has_value());

	CHECK(media::extension_for(media::image_kind::webp) == ".webp");
	CHECK(media::filename_for("robot.tim.hero", media::image_kind::webp) == "robot-tim-hero.webp");
}

TEST_CASE("an SVG is sniffed after a BOM and whitespace, and HTML is not", "[upload_guard][svg]")
{
	const std::string root = "<svg xmlns=\"http://www.w3.org/2000/svg\"/>";
	CHECK(media::sniff(root) == media::image_kind::svg);
	CHECK(media::sniff("\xEF\xBB\xBF" + root) == media::image_kind::svg);
	CHECK(media::sniff(" \r\n\t" + root) == media::image_kind::svg);
	CHECK(media::sniff("\xEF\xBB\xBF\n<?xml version=\"1.0\"?>\n" + root) == media::image_kind::svg);
	CHECK(media::sniff("<!-- Generator: an editor -->" + root) == media::image_kind::svg);

	// "<svg" past the first four kilobytes is not looked for.
	const auto long_comment = "<!--" + std::string(media::sniff_prefix_bytes, 'x') + "-->";
	CHECK_FALSE(media::sniff(long_comment + root).has_value());
	const auto short_comment = "<!--" + std::string(media::sniff_prefix_bytes - 20, 'x') + "-->";
	CHECK(media::sniff(short_comment + root) == media::image_kind::svg);

	// HTML, and things that are only text, are not SVG however much SVG
	// they contain.
	CHECK_FALSE(media::sniff("<!DOCTYPE html><html><body>" + root + "</body></html>").has_value());
	CHECK_FALSE(media::sniff("<html>" + root + "</html>").has_value());
	CHECK_FALSE(media::sniff("hello " + root).has_value());
	CHECK_FALSE(media::sniff("<?xml version=\"1.0\"?><html/>").has_value());
	CHECK_FALSE(media::sniff("\xEF\xBB\xBF   ").has_value());
	// A BOM is skipped once, and only a UTF-8 one.
	CHECK_FALSE(media::sniff("\xFF\xFE" + root).has_value());

	CHECK(media::extension_for(media::image_kind::svg) == ".svg");
	CHECK(media::filename_for("sponsor.acme.logo", media::image_kind::svg) == "sponsor-acme-logo.svg");
}

TEST_CASE("the first-bytes read is long enough for every sniff rule", "[upload_guard]")
{
	CHECK(media::sniff_prefix_bytes == 4096);
}

TEST_CASE("stripping a WebP drops ICCP, EXIF, XMP and unknown chunks and clears their VP8X flags",
          "[upload_guard][webp]")
{
	const auto input = webp_file({
	  {"VP8X", vp8x_payload(vp8x_icc | vp8x_alpha | vp8x_exif | vp8x_xmp)},
	  {"ICCP", "an ICC profile naming a camera"},
	  {"ALPH", "alpha plane"},
	  {"VP8 ", "lossy picture data"},
	  {"EXIF", "GPSLatitude 41.8781 GPSLongitude -87.6298"},
	  {"XMP ", "<x:xmpmeta>Some Phone Camera 12.3</x:xmpmeta>"},
	  {"ZZZZ", "an unknown chunk"},
	});

	const auto result = media::strip_webp(input);
	REQUIRE(result.error.empty());

	CHECK(webp_fourccs(result.bytes) == std::vector<std::string>{"VP8X", "ALPH", "VP8 "});
	const auto flags = vp8x_flags_of(result.bytes);
	CHECK((flags & vp8x_icc) == 0);
	CHECK((flags & vp8x_exif) == 0);
	CHECK((flags & vp8x_xmp) == 0);
	// Alpha is image data, not metadata, and its ALPH chunk was kept.
	CHECK((flags & vp8x_alpha) != 0);

	CHECK(read_le32(result.bytes, 4) == result.bytes.size() - 8);
	CHECK(result.notes.empty());

	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
	CHECK_FALSE(contains(result.bytes, "Some Phone Camera"));
	CHECK_FALSE(contains(result.bytes, "naming a camera"));
	CHECK_FALSE(contains(result.bytes, "unknown chunk"));
	CHECK(contains(result.bytes, "lossy picture data"));
	CHECK(contains(result.bytes, "alpha plane"));
}

TEST_CASE("a simple lossy and a lossless WebP pass through unchanged", "[upload_guard][webp]")
{
	// Odd and even payload lengths, so the pad byte is part of what survives.
	const auto lossy    = webp_file({{"VP8 ", "lossy picture data"}});
	const auto lossless = webp_file({{"VP8L", "lossless picture"}});
	const auto odd      = webp_file({{"VP8L", "odd-length data"}});

	for(const auto& input: {lossy, lossless, odd})
	{
		const auto result = media::strip_webp(input);
		REQUIRE(result.error.empty());
		CHECK(result.bytes == input);
		CHECK(result.notes.empty());
	}
}

TEST_CASE("an animated WebP keeps ANIM and every ANMF in order", "[upload_guard][webp]")
{
	const auto input = webp_file({
	  {"VP8X", vp8x_payload(vp8x_animation | vp8x_exif)},
	  {"ANIM", std::string(6, '\0')},
	  {"ANMF", anmf_payload({{"VP8 ", "frame one"}})},
	  {"ANMF", anmf_payload({{"ALPH", "frame two alpha"}, {"VP8 ", "frame two"}})},
	  // A chunk nested inside a frame is metadata by the same rule as one at
	  // the top level, and the frame's size shrinks to match.
	  {"ANMF", anmf_payload({{"VP8L", "frame three"}, {"XMP ", "nested camera details"}})},
	  {"EXIF", "GPSLatitude 41.8781"},
	});

	const auto result = media::strip_webp(input);
	REQUIRE(result.error.empty());

	CHECK(webp_fourccs(result.bytes) == std::vector<std::string>{"VP8X", "ANIM", "ANMF", "ANMF", "ANMF"});
	CHECK((vp8x_flags_of(result.bytes) & vp8x_animation) != 0);
	CHECK((vp8x_flags_of(result.bytes) & vp8x_exif) == 0);
	CHECK(read_le32(result.bytes, 4) == result.bytes.size() - 8);

	const auto one   = result.bytes.find("frame one");
	const auto two   = result.bytes.find("frame two");
	const auto three = result.bytes.find("frame three");
	REQUIRE(one != std::string::npos);
	REQUIRE(two != std::string::npos);
	REQUIRE(three != std::string::npos);
	CHECK(one < two);
	CHECK(two < three);
	CHECK(contains(result.bytes, "frame two alpha"));
	CHECK_FALSE(contains(result.bytes, "nested camera details"));
	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));

	// The output is itself a WebP the stripper accepts, unchanged.
	const auto again = media::strip_webp(result.bytes);
	REQUIRE(again.error.empty());
	CHECK(again.bytes == result.bytes);
}

TEST_CASE("a VP8X flag claiming EXIF with no EXIF chunk comes out with the flag clear", "[upload_guard][webp]")
{
	const auto input = webp_file({
	  {"VP8X", vp8x_payload(vp8x_exif | vp8x_xmp | vp8x_icc)},
	  {"VP8 ", "lossy picture data"},
	});

	const auto result = media::strip_webp(input);
	REQUIRE(result.error.empty());
	CHECK(webp_fourccs(result.bytes) == std::vector<std::string>{"VP8X", "VP8 "});
	CHECK((vp8x_flags_of(result.bytes) & (vp8x_exif | vp8x_xmp | vp8x_icc)) == 0);
}

TEST_CASE("an EXIF chunk after the image data is dropped", "[upload_guard][webp]")
{
	// The format puts EXIF after the image, so "after the picture" is where
	// a real encoder writes it, not an evasion.
	const auto input = webp_file({
	  {"VP8X", vp8x_payload(vp8x_exif)},
	  {"VP8L", "lossless picture"},
	  {"EXIF", "GPSLatitude 41.8781 GPSLongitude -87.6298"},
	});

	const auto result = media::strip_webp(input);
	REQUIRE(result.error.empty());
	CHECK(webp_fourccs(result.bytes) == std::vector<std::string>{"VP8X", "VP8L"});
	CHECK((vp8x_flags_of(result.bytes) & vp8x_exif) == 0);
	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
	CHECK(read_le32(result.bytes, 4) == result.bytes.size() - 8);
}

TEST_CASE("stripping refuses malformed WebPs", "[upload_guard][webp]")
{
	const auto valid = webp_file({
	  {"VP8X", vp8x_payload(vp8x_exif)},
	  {"VP8 ", "lossy picture data"},
	  {"EXIF", "GPSLatitude 41.8781"},
	});
	REQUIRE(media::strip_webp(valid).error.empty());

	// A truncated header.
	CHECK(refused(media::strip_webp(std::string{"RIFF\x10\x00\x00\x00WEB", 11})));

	// A chunk size past the end, with the RIFF size telling the truth about
	// the file so it is the chunk that lies.
	CHECK(refused(media::strip_webp(riff_webp("VP8 " + le32(1000) + "only ten b"))));

	// A chunk size of 0xFFFFFFFF: an addition that wraps would pass.
	CHECK(refused(media::strip_webp(riff_webp("VP8 " + le32(0xFFFFFFFFu) + "only ten b"))));

	// A RIFF size that lies, in either direction.
	{
		auto larger = valid;
		larger.replace(4, 4, le32(read_le32(valid, 4) + 2));
		CHECK(refused(media::strip_webp(larger)));
		auto smaller = valid;
		smaller.replace(4, 4, le32(read_le32(valid, 4) - 2));
		CHECK(refused(media::strip_webp(smaller)));
	}

	// VP8X not first.
	CHECK(refused(media::strip_webp(webp_file({{"VP8 ", "lossy picture data"}, {"VP8X", vp8x_payload(0)}}))));

	// No image chunk: metadata alone, and nothing at all.
	CHECK(refused(media::strip_webp(webp_file({{"VP8X", vp8x_payload(0)}, {"EXIF", "GPSLatitude 41.8781"}}))));
	CHECK(refused(media::strip_webp(riff_webp(""))));

	// An odd size without its pad byte at the end.
	CHECK(refused(media::strip_webp(riff_webp("VP8 " + le32(11) + "eleven byte"))));

	// A partial chunk header: the RIFF size tells the truth, and one to seven
	// bytes follow the last whole chunk — too few to hold a fourcc and a size.
	for(std::size_t tail = 1; tail < 8; ++tail)
	{
		INFO("trailing bytes: " << tail);
		CHECK(refused(media::strip_webp(
		  riff_webp(webp_chunk("VP8 ", "lossy picture data") + std::string{"VP8 \x01\x00\x00"}.substr(0, tail)))));
	}

	// The same inside an animation frame.
	for(std::size_t tail = 1; tail < 8; ++tail)
	{
		INFO("trailing bytes in the frame: " << tail);
		CHECK(refused(media::strip_webp(webp_file({
		  {"VP8X", vp8x_payload(vp8x_animation)},
		  {"ANIM", std::string(6, '\0')},
		  {"ANMF", anmf_payload({{"VP8 ", "frame one"}}) + std::string{"VP8 \x01\x00\x00"}.substr(0, tail)},
		}))));
	}

	// Nested ANMF lies: a frame chunk claiming more than its frame holds, a
	// frame shorter than its own header, and a frame with no picture in it.
	CHECK(refused(media::strip_webp(webp_file({
	  {"VP8X", vp8x_payload(vp8x_animation)},
	  {"ANIM", std::string(6, '\0')},
	  {"ANMF", std::string(16, '\0') + "VP8 " + le32(500) + "short"},
	}))));
	CHECK(refused(media::strip_webp(webp_file({
	  {"VP8X", vp8x_payload(vp8x_animation)},
	  {"ANIM", std::string(6, '\0')},
	  {"ANMF", std::string(10, '\0')},
	}))));
	CHECK(refused(media::strip_webp(webp_file({
	  {"VP8X", vp8x_payload(vp8x_animation)},
	  {"ANIM", std::string(6, '\0')},
	  {"ANMF", anmf_payload({{"XMP ", "no frame picture"}})},
	}))));

	// A VP8X shorter than its ten bytes, whose flags byte would be read
	// regardless.
	CHECK(refused(media::strip_webp(webp_file({{"VP8X", std::string(4, '\0')}, {"VP8 ", "lossy picture data"}}))));

	// Extended-format chunks with no VP8X to declare them.
	CHECK(refused(media::strip_webp(webp_file({{"ALPH", "alpha plane"}, {"VP8 ", "lossy picture data"}}))));

	// Every prefix short of the whole file, each in its own allocation for the
	// reason the PNG case gives.
	for(std::size_t length = 1; length < valid.size(); ++length)
	{
		const std::vector<char> buffer(valid.begin(), valid.begin() + static_cast<long>(length));
		CHECK(refused(media::strip_webp(std::string_view{buffer.data(), buffer.size()})));
	}

	// Not a WebP at all.
	CHECK(refused(media::strip_webp("")));
	CHECK(refused(media::strip_webp("RIFF" + le32(4) + "WAVE")));
}

TEST_CASE("strip_metadata routes a WebP to strip_webp", "[upload_guard][dispatch][webp]")
{
	const auto input  = webp_file({
    {"VP8X", vp8x_payload(vp8x_exif)},
    {"VP8 ", "lossy picture data"},
    {"EXIF", "GPSLatitude 41.8781"},
  });
	const auto result = media::strip_metadata(input);
	REQUIRE(result.error.empty());
	CHECK_FALSE(contains(result.bytes, "GPSLatitude"));
	CHECK(media::sniff(result.bytes) == media::image_kind::webp);
}

namespace
{
	std::string read_webp_fixture(const std::string& name)
	{
		const std::string path = std::string{NTR_WEBP_FIXTURE_DIR} + "/" + name;
		std::ifstream     in{path, std::ios::binary};
		REQUIRE(in);
		return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
	}

	// Hex, so a mismatch prints as text rather than as raw binary, which
	// Catch2's reporter cannot lay out.
	std::string hex(const std::string& bytes)
	{
		static constexpr char digits[] = "0123456789abcdef";
		std::string           out;
		for(const unsigned char byte: bytes)
		{
			out.push_back(digits[byte >> 4]);
			out.push_back(digits[byte & 0x0F]);
		}
		return out;
	}

	// Every top-level picture chunk whole, and each ANMF's frame header and
	// nested chunks, in order and in hex: what the picture is made of.
	std::vector<std::string> picture_chunks_of(const std::string& webp)
	{
		std::vector<std::string> out;
		std::size_t              pos = 12;
		while(pos + 8 <= webp.size())
		{
			const auto fourcc = webp.substr(pos, 4);
			const auto size   = read_le32(webp, pos + 4);
			if(fourcc == "VP8 " || fourcc == "VP8L" || fourcc == "ALPH" || fourcc == "ANIM")
			{
				out.push_back(hex(webp.substr(pos, 8 + size)));
			}
			if(fourcc == "ANMF")
			{
				// The frame header, then the frame's own chunks.
				out.push_back("ANMF header " + hex(webp.substr(pos + 8, 16)));
				std::size_t inner = pos + 8 + 16;
				while(inner + 8 <= pos + 8 + size)
				{
					const auto inner_size = read_le32(webp, inner + 4);
					out.push_back(hex(webp.substr(inner, 8 + inner_size)));
					inner += 8 + inner_size + (inner_size % 2);
				}
			}
			pos += 8 + size + (size % 2);
		}
		return out;
	}
} // namespace

TEST_CASE("real lossy, lossless and animated WebPs lose their EXIF, XMP and ICC and keep the picture",
          "[upload_guard][webp]")
{
	// Written by libwebp through Pillow (tests/fixtures/webp/make_fixtures.py),
	// each carrying fake camera and GPS details in EXIF, an XMP packet, and an
	// ICC profile — so this is the layout a real encoder emits, not only our
	// own reading of it in webp_fixtures.hpp.
	for(const std::string name: {"lossy.webp", "lossless.webp", "animated.webp"})
	{
		INFO("fixture: " << name);
		const auto input = read_webp_fixture(name);

		REQUIRE(media::sniff(input) == media::image_kind::webp);
		// The fixture really does carry what is to be removed.
		const auto before = webp_fourccs(input);
		REQUIRE(std::ranges::find(before, "EXIF") != before.end());
		REQUIRE(std::ranges::find(before, "XMP ") != before.end());
		REQUIRE(std::ranges::find(before, "ICCP") != before.end());
		REQUIRE((vp8x_flags_of(input) & (vp8x_icc | vp8x_exif | vp8x_xmp)) == (vp8x_icc | vp8x_exif | vp8x_xmp));
		REQUIRE(contains(input, "FixtureCam"));

		const auto result = media::strip_webp(input);
		REQUIRE(result.error.empty());
		CHECK(result.notes.empty());

		const auto after = webp_fourccs(result.bytes);
		CHECK(std::ranges::find(after, "EXIF") == after.end());
		CHECK(std::ranges::find(after, "XMP ") == after.end());
		CHECK(std::ranges::find(after, "ICCP") == after.end());
		CHECK_FALSE(contains(result.bytes, "FixtureCam"));
		CHECK_FALSE(contains(result.bytes, "FIXTURE-SERIAL"));

		CHECK((vp8x_flags_of(result.bytes) & (vp8x_icc | vp8x_exif | vp8x_xmp)) == 0);
		// Alpha and animation are about the picture, and survive as they were.
		CHECK((vp8x_flags_of(result.bytes) & (vp8x_alpha | vp8x_animation)) ==
		      (vp8x_flags_of(input) & (vp8x_alpha | vp8x_animation)));
		CHECK(read_le32(result.bytes, 4) == result.bytes.size() - 8);

		// Byte-identical picture data: copied, never re-encoded.
		const auto picture = picture_chunks_of(input);
		REQUIRE_FALSE(picture.empty());
		CHECK(picture_chunks_of(result.bytes) == picture);
	}
}
