#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "qr/galois.hpp"

TEST_CASE("the field's multiplicative identity behaves")
{
	// GF(256) under the QR generator 0x11D. These four hold in any correct
	// implementation and fail loudly in a table built with the wrong
	// primitive polynomial — which is the classic way to get an encoder that
	// produces plausible-looking, unscannable output.
	CHECK(qr::gf_multiply(0, 5) == 0);
	CHECK(qr::gf_multiply(1, 5) == 5);
	CHECK(qr::gf_multiply(5, 1) == 5);
}

TEST_CASE("multiplication is commutative across the whole field")
{
	for(int a = 0; a < 256; ++a)
	{
		for(int b = 0; b < 256; ++b)
		{
			REQUIRE(qr::gf_multiply(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b))
			        == qr::gf_multiply(static_cast<std::uint8_t>(b), static_cast<std::uint8_t>(a)));
		}
	}
}

TEST_CASE("every non-zero element has a multiplicative inverse")
{
	// True only if the log/antilog tables really do span the field. A table
	// built with an off-by-one in the antilog loop passes simpler tests and
	// fails this one.
	for(int a = 1; a < 256; ++a)
	{
		bool found = false;
		for(int b = 1; b < 256 && !found; ++b)
		{
			found = qr::gf_multiply(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b)) == 1;
		}
		REQUIRE(found);
	}
}

TEST_CASE("the known-answer vector from the QR specification")
{
	// The specification's own worked example: the 16 data codewords of a
	// version 1-M "HELLO WORLD" symbol, and the 10 error-correction
	// codewords they produce. This is the vector to trust — it exercises the
	// generator polynomial, the polynomial division, and the byte order all
	// at once.
	const std::vector<std::uint8_t> data{0x10, 0x20, 0x0C, 0x56, 0x61, 0x80, 0xEC, 0x11,
	                                      0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11, 0xEC, 0x11};
	const std::vector<std::uint8_t> expected{0xA5, 0x24, 0xD4, 0xC1, 0xED,
	                                          0x36, 0xC7, 0x87, 0x2C, 0x55};
	CHECK(qr::ec_codewords(data, 10) == expected);
}

TEST_CASE("the number of codewords asked for is the number returned")
{
	const std::vector<std::uint8_t> data(16, 0x42);
	for(const std::size_t count: {7U, 10U, 13U, 15U, 16U, 17U, 18U, 20U, 22U, 24U, 26U, 28U, 30U})
	{
		REQUIRE(qr::ec_codewords(data, count).size() == count);
	}
}

TEST_CASE("all-zero data still produces the right number of codewords")
{
	// Degenerate but reachable: a block of padding. The remainder is zero,
	// and an implementation that returns early on a zero remainder returns
	// too few codewords — which corrupts the interleave downstream, far from
	// the cause.
	CHECK(qr::ec_codewords(std::vector<std::uint8_t>(16, 0), 10).size() == 10);
}
