#include <catch2/catch_test_macros.hpp>

#include <string>

#include "qr/encoder.hpp"

TEST_CASE("the real claim URL picks version 6")
{
	// 100 characters: "https://" + host + "/claim/" + a 64-character hex
	// token. Version 5-M holds 84 bytes and version 6-M holds 106, so this
	// is the one that fits. If this ever changes, the QR gets bigger and
	// still works — but the test says out loud what the live input is.
	const std::string url = "https://northtownrobotics.com/claim/" + std::string(64, 'a');
	REQUIRE(url.size() == 100);

	const auto encoded = qr::encode(url);
	REQUIRE(encoded.has_value());
	CHECK(encoded->version == 6);
}

TEST_CASE("a short string picks the smallest version that fits")
{
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	CHECK(encoded->version == 1);
}

TEST_CASE("the codeword count matches the version's total")
{
	// Data plus error correction must exactly fill the symbol. A short
	// count means the padding or the interleave is wrong, and the failure
	// would otherwise surface as an unscannable code with no clue why.
	struct expectation { std::string text; int version; std::size_t total; };
	const expectation cases[]{
	  {std::string(10, 'x'), 1, 26},   {std::string(20, 'x'), 2, 44},
	  {std::string(40, 'x'), 3, 70},   {std::string(60, 'x'), 4, 100},
	  {std::string(80, 'x'), 5, 134},  {std::string(100, 'x'), 6, 172},
	  {std::string(120, 'x'), 7, 196}, {std::string(150, 'x'), 8, 242},
	  {std::string(175, 'x'), 9, 292}, {std::string(210, 'x'), 10, 346},
	};
	for(const auto& c: cases)
	{
		const auto encoded = qr::encode(c.text);
		REQUIRE(encoded.has_value());
		CHECK(encoded->version == c.version);
		CHECK(encoded->codewords.size() == c.total);
	}
}

TEST_CASE("exactly at version 10's capacity still encodes")
{
	// 213 bytes is the last input that fits. The boundary matters: an
	// off-by-one here refuses a legitimate URL.
	const auto encoded = qr::encode(std::string(213, 'x'));
	REQUIRE(encoded.has_value());
	CHECK(encoded->version == 10);
}

TEST_CASE("one byte past capacity is REFUSED, not silently grown")
{
	// The property the whole design rests on. A truncated URL still scans —
	// into a broken link — and that failure lands on a student holding a
	// phone, far from anyone who could diagnose it.
	const auto encoded = qr::encode(std::string(214, 'x'));
	REQUIRE_FALSE(encoded.has_value());
	CHECK(encoded.error() == qr::encode_error::too_long);
}

TEST_CASE("an empty string encodes rather than refusing")
{
	// Degenerate but not an error: byte mode with a length of zero is a
	// valid symbol. Refusing it would be a surprise for a caller that has
	// not checked, and there is no caller-visible reason to.
	CHECK(qr::encode("").has_value());
}

TEST_CASE("the first codewords carry the mode indicator and length")
{
	// Byte mode is 0100, and for versions 1-9 the character count is 8 bits.
	// So "hi" begins 0100 0000 0010 0110 1000 ... — 0x40, 0x26, 0x86...
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	REQUIRE(encoded->codewords.size() >= 3);
	CHECK(encoded->codewords[0] == 0x40);
	CHECK(encoded->codewords[1] == 0x26);
	CHECK(encoded->codewords[2] == 0x86);
}

TEST_CASE("padding alternates the two specified pad bytes")
{
	// After the terminator, the remaining data codewords are 0xEC and 0x11
	// alternating. A single repeated pad byte produces a symbol that still
	// decodes, so only a direct assertion catches it.
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	// Version 1-M: 16 data codewords, of which "hi" uses 4 (mode+len+2 chars,
	// spilling into a 4th). The rest alternate starting at 0xEC.
	CHECK(encoded->codewords[4] == 0xEC);
	CHECK(encoded->codewords[5] == 0x11);
	CHECK(encoded->codewords[6] == 0xEC);
}
