#include <catch2/catch_test_macros.hpp>

#include "qr/encoder.hpp"
#include "qr/matrix.hpp"

namespace
{
	qr::matrix placed(const std::string& text)
	{
		const auto encoded = qr::encode(text);
		REQUIRE(encoded.has_value());
		return qr::place(*encoded);
	}
} // namespace

TEST_CASE("the matrix is the right size for its version")
{
	CHECK(placed("hi").size() == 21);                        // version 1
	CHECK(placed(std::string(100, 'x')).size() == 41);       // version 6
}

TEST_CASE("the three finder patterns are where they must be")
{
	// A 7x7 concentric square in three corners — dark ring, light ring, dark
	// 3x3 core. Every decoder locates the symbol by these first, so an error
	// here means nothing scans at all.
	const auto m = placed("hi");
	const int  n = m.size();
	for(const auto& origin: {std::pair{0, 0}, std::pair{0, n - 7}, std::pair{n - 7, 0}})
	{
		const auto [r0, c0] = origin;
		CHECK(m.dark(r0 + 0, c0 + 0));
		CHECK(m.dark(r0 + 6, c0 + 6));
		CHECK_FALSE(m.dark(r0 + 1, c0 + 1)); // the light ring
		CHECK(m.dark(r0 + 3, c0 + 3));       // the dark core
	}
}

TEST_CASE("the fourth corner has no finder pattern")
{
	// The absence is what tells a decoder the symbol's orientation.
	const auto m = placed("hi");
	const int  n = m.size();
	CHECK_FALSE(m.dark(n - 1, n - 1));
}

TEST_CASE("the timing patterns alternate")
{
	// Row 6 and column 6, between the finders: dark at even coordinates.
	const auto m = placed("hi");
	for(int i = 8; i < m.size() - 8; ++i)
	{
		CHECK(m.dark(6, i) == (i % 2 == 0));
		CHECK(m.dark(i, 6) == (i % 2 == 0));
	}
}

TEST_CASE("the dark module is set")
{
	// One module, always dark, at (4v+9, 8). Easy to forget entirely; the
	// symbol still looks right to a human and fails at the decoder.
	const auto m = placed("hi");
	CHECK(m.dark(4 * 1 + 9, 8));
}

TEST_CASE("version 1 has no alignment pattern and version 2 has one")
{
	// Version 1 is the only one without. An implementation that places one
	// anyway overwrites data.
	CHECK(placed("hi").size() == 21);
	const auto m2 = placed(std::string(20, 'x'));
	REQUIRE(m2.size() == 25);
	// Version 2's single alignment pattern is centred at (18, 18): a 5x5
	// concentric square.
	CHECK(m2.dark(18, 18));
	CHECK_FALSE(m2.dark(17, 18));
	CHECK(m2.dark(16, 18));
}

TEST_CASE("every function-pattern module is marked reserved")
{
	// The data placement walk skips reserved modules. If a module is drawn
	// but not reserved, data overwrites it; if reserved but not drawn, a
	// data bit goes missing. Both fail only at the decoder.
	const auto m = placed("hi");
	CHECK(m.reserved(0, 0));       // finder
	CHECK(m.reserved(6, 10));      // timing
	CHECK(m.reserved(8, 0));       // format information
	CHECK_FALSE(m.reserved(10, 10));
}

TEST_CASE("every non-reserved module has been written")
{
	// The zigzag walk must consume exactly the available modules. This
	// catches a walk that terminates early — which leaves a block of the
	// symbol at its initialised value and decodes to garbage.
	const auto m = placed(std::string(100, 'x'));
	int unwritten = 0;
	for(int r = 0; r < m.size(); ++r)
	{
		for(int c = 0; c < m.size(); ++c)
		{
			if(!m.reserved(r, c) && !m.written(r, c))
			{
				++unwritten;
			}
		}
	}
	CHECK(unwritten == 0);
}
