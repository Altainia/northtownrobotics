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

// ---------------------------------------------------------------------------
// Task 4: masking, penalty scoring, and format information.
// ---------------------------------------------------------------------------

TEST_CASE("mask 0 is the checkerboard")
{
	CHECK(qr::mask_applies(0, 0, 0));
	CHECK_FALSE(qr::mask_applies(0, 0, 1));
	CHECK(qr::mask_applies(0, 1, 1));
}

TEST_CASE("each mask formula matches the standard")
{
	// (row + col) % 2, row % 2, col % 3, (row + col) % 3,
	// (row/2 + col/3) % 2, (r*c)%2 + (r*c)%3, ((r*c)%2 + (r*c)%3) % 2,
	// ((r+c)%2 + (r*c)%3) % 2 — all "== 0" means the module flips.
	for(int r = 0; r < 20; ++r)
	{
		for(int c = 0; c < 20; ++c)
		{
			CHECK(qr::mask_applies(0, r, c) == ((r + c) % 2 == 0));
			CHECK(qr::mask_applies(1, r, c) == (r % 2 == 0));
			CHECK(qr::mask_applies(2, r, c) == (c % 3 == 0));
			CHECK(qr::mask_applies(3, r, c) == ((r + c) % 3 == 0));
			CHECK(qr::mask_applies(4, r, c) == ((r / 2 + c / 3) % 2 == 0));
			CHECK(qr::mask_applies(5, r, c) == ((r * c) % 2 + (r * c) % 3 == 0));
			CHECK(qr::mask_applies(6, r, c) == (((r * c) % 2 + (r * c) % 3) % 2 == 0));
			CHECK(qr::mask_applies(7, r, c) == (((r + c) % 2 + (r * c) % 3) % 2 == 0));
		}
	}
}

TEST_CASE("penalty rule 1 scores runs of five or more")
{
	// Five in a row scores 3; each module beyond that adds 1. A blank
	// matrix is all-light, so every row and column is one long run.
	qr::matrix m{1};
	const int  n = m.size(); // 21
	// 21 rows + 21 columns, each a run of 21: 3 + (21 - 5) = 19 each.
	CHECK(qr::penalty_adjacent(m) == 2 * n * (3 + (n - 5)));
}

TEST_CASE("penalty rule 2 scores every 2x2 block of one colour")
{
	// An all-light 21x21 has 20*20 such blocks, at 3 apiece.
	qr::matrix m{1};
	CHECK(qr::penalty_blocks(m) == 20 * 20 * 3);
}

TEST_CASE("penalty rule 3 scores the finder-like pattern")
{
	// 1011101 preceded or followed by four light modules, in a row or a
	// column, scores 40 — it is the sequence a decoder mistakes for a
	// finder. Build one row containing exactly one occurrence.
	qr::matrix m{1};
	const bool pattern[]{true, false, true, true, true, false, true,
	                      false, false, false, false};
	for(int i = 0; i < 11; ++i)
	{
		m.set(10, i, pattern[i]);
	}
	CHECK(qr::penalty_finderlike(m) == 40);
}

TEST_CASE("penalty rule 3 scores the finder-like pattern down a column too")
{
	// The transpose of the case above, and not a duplicate of it:
	// penalty_finderlike scans rows AND columns, and deleting the column
	// half of its score left all of this file's other cases passing. The
	// row test lays its eleven modules along row 10; this one lays the
	// same eleven down column 10, and asserts the same 40. Whichever half
	// is missing, exactly one of the two now reads zero.
	qr::matrix m{1};
	const bool pattern[]{true, false, true, true, true, false, true,
	                      false, false, false, false};
	for(int i = 0; i < 11; ++i)
	{
		m.set(i, 10, pattern[i]);
	}
	CHECK(qr::penalty_finderlike(m) == 40);
}

TEST_CASE("penalty rule 4 scores the dark/light imbalance")
{
	// All light is 0% dark, 50 percentage points off, which is ten steps of
	// five: 10 * 10 = 100.
	qr::matrix m{1};
	CHECK(qr::penalty_balance(m) == 100);
}

TEST_CASE("rule 4 scores a balanced matrix at zero")
{
	// Exactly half dark scores nothing. Without this, a rule that always
	// returns 100 passes the test above.
	qr::matrix m{1};
	int set_dark = (m.size() * m.size()) / 2;
	for(int r = 0; r < m.size() && set_dark > 0; ++r)
	{
		for(int c = 0; c < m.size() && set_dark > 0; ++c)
		{
			m.set(r, c, true);
			--set_dark;
		}
	}
	CHECK(qr::penalty_balance(m) == 0);
}

TEST_CASE("finalize picks a mask and records which one in the format bits")
{
	// The format information encodes the EC level and the mask, twice, with
	// a BCH code. A symbol whose format bits name a different mask than the
	// one applied decodes to noise everywhere — this is the single most
	// damaging thing that can go wrong in this task.
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	const auto m = qr::finalize(*encoded);
	// The two copies of the format information must agree.
	for(int i = 0; i < 15; ++i)
	{
		INFO("format bit " << i);
		CHECK(qr::format_bit_primary(m, i) == qr::format_bit_secondary(m, i));
	}
}

TEST_CASE("the format-information BCH matches the published table")
{
	// Computed, never transcribed: 5 data bits (EC level M = 00, then the
	// 3 mask bits), extended by the BCH(15,5) code with generator
	// x^10+x^8+x^5+x^4+x^2+x+1 = 0b10100110111, then XORed with
	// 0b101010000010010.
	//
	// The generator polynomial and the XOR constant were both checked
	// against Wikipedia's "QR code" article, which names the code as a
	// "(15,5) triple error-correcting BCH code" with exactly that
	// generator and states the mask pattern as 101010000010010. The
	// resulting values below are the level-M row of thonky.com's published
	// format-string table (the same reference used for the alignment
	// centres and the version-information strings), reproduced here
	// verbatim — all 32 entries of the full four-level table matched.
	//
	// A wrong generator would almost certainly not produce a code with the
	// BCH(15,5) minimum distance of 7; all 32 computed strings do.
	CHECK(qr::detail::format_information_for_testing(0) == 0b101010000010010u);
	CHECK(qr::detail::format_information_for_testing(1) == 0b101000100100101u);
	CHECK(qr::detail::format_information_for_testing(2) == 0b101111001111100u);
	CHECK(qr::detail::format_information_for_testing(3) == 0b101101101001011u);
	CHECK(qr::detail::format_information_for_testing(4) == 0b100010111111001u);
	CHECK(qr::detail::format_information_for_testing(5) == 0b100000011001110u);
	CHECK(qr::detail::format_information_for_testing(6) == 0b100111110010111u);
	CHECK(qr::detail::format_information_for_testing(7) == 0b100101010100000u);
}

TEST_CASE("the format bits decode back to the mask actually applied")
{
	// The agreement test above only proves the two copies were written
	// from one value — it passes just as happily when that one value names
	// the wrong mask. This is the check that does not: recover the mask
	// from the written bits and compare it against the mask whose pattern
	// is actually present in the symbol, established independently by
	// XORing the finalized symbol back against the unmasked placement.
	for(const std::string& text: {std::string("hi"), std::string(20, 'x'),
	                              std::string(100, 'x'), std::string(120, 'x')})
	{
		INFO("text length " << text.size());
		const auto encoded = qr::encode(text);
		REQUIRE(encoded.has_value());
		const auto unmasked = qr::place(*encoded);
		const auto m        = qr::finalize(*encoded);

		// Which mask pattern is physically present? Find the one whose
		// flips explain every difference between placed and finalized.
		int applied = -1;
		for(int mask = 0; mask < 8; ++mask)
		{
			bool matches = true;
			for(int r = 0; r < m.size() && matches; ++r)
			{
				for(int c = 0; c < m.size() && matches; ++c)
				{
					if(m.reserved(r, c))
					{
						continue; // masking never touches function patterns
					}
					const bool expected = unmasked.dark(r, c) != qr::mask_applies(mask, r, c);
					if(m.dark(r, c) != expected)
					{
						matches = false;
					}
				}
			}
			if(matches)
			{
				applied = mask;
				break;
			}
		}
		REQUIRE(applied >= 0); // some mask must explain the symbol

		CHECK(qr::detail::mask_from_format_for_testing(m) == applied);
	}
}

TEST_CASE("a finalized symbol matches an independent reference encoder")
{
	// The end-to-end pin. Mask choice, mask application, format value and
	// format placement are each individually invisible above this layer —
	// a wrong mask still scans in good light, and every test that only
	// looks at the symbol's own internal consistency passes regardless.
	//
	// This is the module grid Nayuki's qrcodegen 1.8.0 produces for
	// byte-mode "hi" at version 1, error correction level M — an
	// independent implementation, and the closest of the three checked to
	// a literal transcription of ISO/IEC 18004. All 441 modules match,
	// which pins the codewords, the data walk, the chosen mask, the
	// format-information value and both of its placements at once.
	//
	// python-qrcode 8.x produces byte-identical codewords for this input
	// too. (segno 1.6.6 does not: it emits an extra 0x00 codeword before
	// the pad codewords, so its symbols differ from both — it was not used
	// as the reference here.)
	//
	// Version 7 (std::string(120, 'x')) is also byte-identical to
	// qrcodegen; the two symbols where the mask choice differs are
	// explained in the comment on penalty_finderlike / penalty_balance in
	// matrix.cpp.
	const char* const reference[]{
		"111111100111101111111",
		"100000100110101000001",
		"101110101101101011101",
		"101110101100101011101",
		"101110101001101011101",
		"100000101100101000001",
		"111111101010101111111",
		"000000001011100000000",
		"101111100000101111100",
		"011101010010100100001",
		"001100110101010011110",
		"111010000100000110100",
		"111010100001010010101",
		"000000001001111001001",
		"111111100010101100010",
		"100000101111111001001",
		"101110101000100100100",
		"101110101110100100100",
		"101110101001010011100",
		"100000100110000110100",
		"111111101011010011110",
	};

	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	const auto m = qr::finalize(*encoded);
	REQUIRE(m.size() == 21);

	int mismatches = 0;
	for(int r = 0; r < 21; ++r)
	{
		for(int c = 0; c < 21; ++c)
		{
			if(m.dark(r, c) != (reference[r][c] == '1'))
			{
				++mismatches;
			}
		}
	}
	CHECK(mismatches == 0);
}
