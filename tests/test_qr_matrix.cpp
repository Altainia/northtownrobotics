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
	// The absence is what tells a decoder the symbol's orientation. Checking
	// dark(n-1, n-1) alone is coupled to "hi"'s encoded payload — that one
	// module happens to be a data bit that happens to be 0, so the check
	// would pass by accident even with a finder pattern nearby. Assert the
	// absence of the pattern itself instead: no module in that whole 7x7
	// corner is a function-pattern module at all.
	const auto m = placed("hi");
	const int  n = m.size();
	for(int r = n - 7; r < n; ++r)
	{
		for(int c = n - 7; c < n; ++c)
		{
			CHECK_FALSE(m.reserved(r, c));
		}
	}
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
	// anyway overwrites data. Checking size() alone (the original form of
	// this check) asserts nothing about alignment at all — assert the
	// actual claim: no reserved module exists anywhere outside the three
	// finder patterns (with their separators and adjoining format-info
	// strip) and the timing cross. An alignment pattern placed anywhere
	// else — the classic bug being guarded against, an implementation that
	// forgets to special-case version 1 — would show up as a reserved
	// module in this sweep.
	const auto m1 = placed("hi");
	const int  n1 = m1.size();
	REQUIRE(n1 == 21);
	for(int r = 0; r < n1; ++r)
	{
		for(int c = 0; c < n1; ++c)
		{
			const bool top_left_zone    = (r <= 8 && c <= 8);
			const bool top_right_zone   = (r <= 8 && c >= n1 - 8);
			const bool bottom_left_zone = (r >= n1 - 8 && c <= 8);
			const bool timing_line      = (r == 6 || c == 6);
			if(top_left_zone || top_right_zone || bottom_left_zone || timing_line)
			{
				continue; // legitimate finder/separator/format-info/timing territory
			}
			CHECK_FALSE(m1.reserved(r, c));
		}
	}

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
	const int  n = m.size();
	CHECK(m.reserved(0, 0));       // finder
	CHECK(m.reserved(6, 10));      // timing
	CHECK(m.reserved(8, 0));       // format information, first copy
	CHECK(m.reserved(8, n - 1));   // format information, second copy (top-right)
	CHECK(m.reserved(n - 7, 8));   // format information, second copy (bottom-left)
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

TEST_CASE("the version-information BCH matches a published value")
{
	// Pinned against thonky.com's published version-information strings —
	// the same reference the alignment-centre table was checked against.
	// No mask is applied to version information, unlike format information.
	CHECK(qr::detail::version_information_for_testing(7) == 0b000111110010010100u);
	CHECK(qr::detail::version_information_for_testing(8) == 0b001000010110111100u);
	CHECK(qr::detail::version_information_for_testing(9) == 0b001001101010011001u);
	CHECK(qr::detail::version_information_for_testing(10) == 0b001010010011010011u);
}

TEST_CASE("version information is reserved for version 7 and above")
{
	// Two 3x6 blocks, unwritten by the plan this task was originally given:
	// the data walk would otherwise write codewords straight into these 36
	// modules and displace everything placed after them. std::string(120,
	// 'x') is pinned to version 7 by test_qr_encoder.cpp's own version
	// table.
	const auto m = placed(std::string(120, 'x'));
	const int  n = m.size();
	REQUIRE(n == 45); // version 7

	for(int c = 0; c < 6; ++c)
	{
		for(int r = 0; r < 3; ++r)
		{
			CHECK(m.reserved(n - 11 + r, c));
		}
	}
	for(int r = 0; r < 6; ++r)
	{
		for(int c = 0; c < 3; ++c)
		{
			CHECK(m.reserved(r, n - 11 + c));
		}
	}
}

TEST_CASE("the free-module count for version 7 accounts for the version-information blocks")
{
	// A stronger form of the same claim: the number of non-reserved modules
	// must equal exactly the number of codeword bits qr::encode() produced
	// (version 7 has zero "remainder bits" in the QR spec, unlike versions
	// 2-6). Without the version-information blocks reserved, this comes out
	// 36 too high — the two blocks' worth of modules the data walk would
	// otherwise wrongly claim as free.
	const auto encoded = qr::encode(std::string(120, 'x'));
	REQUIRE(encoded.has_value());
	REQUIRE(encoded->version == 7);
	const auto m = qr::place(*encoded);

	int free_modules = 0;
	for(int r = 0; r < m.size(); ++r)
	{
		for(int c = 0; c < m.size(); ++c)
		{
			if(!m.reserved(r, c))
			{
				++free_modules;
			}
		}
	}
	CHECK(free_modules == static_cast<int>(encoded->codewords.size()) * 8);
}
