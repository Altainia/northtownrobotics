#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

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

TEST_CASE("the character count is 16 bits from version 10, not 8")
{
	// The exact discontinuity the capacity correction exists for: versions
	// 1-9 use an 8-bit character-count field, version 10 uses 16 bits. A
	// version-1-9 payload can't tell these apart (both fields are read the
	// same way up to their own width), so this has to be a version-10 case.
	//
	// 213 bytes of 'A' (0x41, high nibble 0100) selects version 10. Mode is
	// 0100, then the 16-bit count of 213 is 0000000011010101:
	//   byte0 = mode(0100) + count[0:4](0000)   = 0x40
	//   byte1 = count[4:12](00001101)           = 0x0D
	//   byte2 = count[12:16](0101) + 'A' hi nibble(0100) = 0x54
	// This checks the pre-interleave bit stream directly (not qr::encode's
	// interleaved output): version 10 has five blocks, so encode()'s own
	// codewords[1] and [2] are the *second* and *third* blocks' first
	// codewords, not the header's continuation — see the interleave tests
	// below for why that distinction matters.
	const std::string text(213, 'A');
	const auto         data = qr::detail::build_data_codewords_for_testing(text, 10);
	REQUIRE(data.size() >= 3);
	CHECK(data[0] == 0x40);
	CHECK(data[1] == 0x0D);
	CHECK(data[2] == 0x54);
}

TEST_CASE("interleaving pins the real block order for version 9")
{
	// Version 9 is 5 blocks in two unequal-sized groups: 3 of 36 data
	// codewords, then 2 of 37. That unevenness is exactly what a naive
	// block-concatenation can fake past every other test in this file:
	// the length test only checks totals, and "hi" (version 1, a single
	// block) makes interleaving the identity function. Synthetic data
	// (data[i] == i) makes the block boundaries readable directly in the
	// assertions instead of requiring the reader to decode a real bit
	// stream: block offsets are 0, 36, 72, 108, 145.
	const int                 n = qr::detail::data_codewords_for_testing(9);
	REQUIRE(n == 182); // 3*36 + 2*37
	std::vector<std::uint8_t> data(static_cast<std::size_t>(n));
	for(std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i);

	const auto result = qr::detail::interleave_for_testing(9, data);
	REQUIRE(result.size() == 292); // 182 data + 5*22 EC

	// idx=0 across all five blocks: each block's first data codeword.
	const std::vector<std::uint8_t> head(result.begin(), result.begin() + 5);
	CHECK(head == std::vector<std::uint8_t>{0, 36, 72, 108, 145});

	// idx=35 is the last index the three 36-long group-1 blocks have, so
	// all five blocks still contribute there; idx=36 only the two 37-long
	// group-2 blocks do — this is the short-block skip a plain
	// concatenation has no equivalent of.
	const std::vector<std::uint8_t> tail(result.begin() + 175, result.begin() + 182);
	CHECK(tail == std::vector<std::uint8_t>{35, 71, 107, 143, 180, 144, 181});
}

TEST_CASE("interleaving pins the real block order for version 10")
{
	// Version 10 is the version this encoder actually ships up to: 4
	// blocks of 43 data codewords, then 1 of 44. Same synthetic-data
	// technique as version 9's case, applied to the version whose
	// interleave order matters most directly to what gets built.
	const int                 n = qr::detail::data_codewords_for_testing(10);
	REQUIRE(n == 216); // 4*43 + 1*44
	std::vector<std::uint8_t> data(static_cast<std::size_t>(n));
	for(std::size_t i = 0; i < data.size(); ++i) data[i] = static_cast<std::uint8_t>(i);

	const auto result = qr::detail::interleave_for_testing(10, data);
	REQUIRE(result.size() == 346); // 216 data + 5*26 EC

	const std::vector<std::uint8_t> head(result.begin(), result.begin() + 5);
	CHECK(head == std::vector<std::uint8_t>{0, 43, 86, 129, 172});

	// idx=42 is the last index all five blocks share (the four 43-long
	// blocks' last, and still within the 44-long fifth block); idx=43 only
	// the fifth block has.
	const std::vector<std::uint8_t> tail(result.begin() + 210, result.begin() + 216);
	CHECK(tail == std::vector<std::uint8_t>{42, 85, 128, 171, 214, 215});
}
