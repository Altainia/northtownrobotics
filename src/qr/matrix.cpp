#include "qr/matrix.hpp"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace qr
{
	matrix::matrix(int version):
	  size_(modules_for(version)),
	  dark_(static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_), false),
	  reserved_(static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_), false),
	  written_(static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_), false)
	{
	}

	void matrix::set(int row, int col, bool value)
	{
		const std::size_t i = index(row, col);
		dark_[i]            = value;
		written_[i]         = true;
	}

	void matrix::mark_reserved(int row, int col, bool value)
	{
		reserved_[index(row, col)] = value;
	}

	namespace
	{
		// Row/column centres for the alignment patterns, indexed by version
		// (index 0 = version 1). An alignment pattern is placed at every
		// pairwise combination of a version's own list, except the three
		// that collide with a finder pattern.
		//
		// Verified against the ISO/IEC 18004 Annex E alignment-pattern
		// table (as reproduced by thonky.com's QR tutorial) — the same
		// reference encoder.cpp cites for its EC block table. Version 1
		// through version 10 match that reference exactly; short rows are
		// zero-padded below and the padding is never a real centre because
		// every real centre is >= 6.
		constexpr int alignment_centres[][3]{
		  {0, 0, 0},   // v1 - none
		  {6, 18, 0},  // v2
		  {6, 22, 0},  // v3
		  {6, 26, 0},  // v4
		  {6, 30, 0},  // v5
		  {6, 34, 0},  // v6
		  {6, 22, 38}, // v7
		  {6, 24, 42}, // v8
		  {6, 26, 46}, // v9
		  {6, 28, 50}, // v10
		};

		std::vector<int> centres_for(int version)
		{
			std::vector<int> result;
			for(int v: alignment_centres[version - 1])
			{
				if(v != 0)
				{
					result.push_back(v);
				}
			}
			return result;
		}

		// A 7x7 finder pattern with its one-module light separator, clipped
		// to the symbol at whichever edges the finder itself touches (a
		// corner finder has no separator past the symbol boundary — there
		// is nothing there to separate it from).
		void draw_finder(matrix& m, int fr, int fc)
		{
			const int n = m.size();
			for(int dr = 0; dr < 7; ++dr)
			{
				for(int dc = 0; dc < 7; ++dc)
				{
					const bool border = (dr == 0 || dr == 6 || dc == 0 || dc == 6);
					const bool ring   = (dr == 1 || dr == 5 || dc == 1 || dc == 5);
					m.set(fr + dr, fc + dc, border || !ring);
					m.mark_reserved(fr + dr, fc + dc);
				}
			}
			for(int r = fr - 1; r <= fr + 7; ++r)
			{
				if(r < 0 || r >= n)
				{
					continue;
				}
				for(int c = fc - 1; c <= fc + 7; ++c)
				{
					if(c < 0 || c >= n)
					{
						continue;
					}
					const bool in_finder = (r >= fr && r <= fr + 6 && c >= fc && c <= fc + 6);
					if(in_finder)
					{
						continue;
					}
					m.set(r, c, false);
					m.mark_reserved(r, c);
				}
			}
		}

		// A 5x5 alignment pattern: dark centre, light ring, dark border.
		void draw_alignment_pattern(matrix& m, int cr, int cc)
		{
			for(int dr = -2; dr <= 2; ++dr)
			{
				for(int dc = -2; dc <= 2; ++dc)
				{
					const int dist = std::max(std::abs(dr), std::abs(dc));
					m.set(cr + dr, cc + dc, dist != 1);
					m.mark_reserved(cr + dr, cc + dc);
				}
			}
		}

		void draw_alignment(matrix& m, int version)
		{
			const std::vector<int> centres = centres_for(version);
			if(centres.empty())
			{
				return;
			}
			const int first = centres.front();
			const int last  = centres.back();
			for(int r: centres)
			{
				for(int c: centres)
				{
					if(r == first && c == first)
						continue; // collides with the top-left finder
					if(r == first && c == last)
						continue; // collides with the top-right finder
					if(r == last && c == first)
						continue; // collides with the bottom-left finder
					draw_alignment_pattern(m, r, c);
				}
			}
		}

		// Row 6 and column 6, between the finder patterns, alternating dark
		// at even coordinates. Drawn after alignment patterns and skipping
		// any module an alignment pattern already claimed: for version 7
		// and up, some alignment centres sit on row/column 6 themselves,
		// and the alignment pattern takes precedence there, same as a real
		// decoder expects.
		void draw_timing(matrix& m)
		{
			const int n = m.size();
			for(int i = 8; i <= n - 9; ++i)
			{
				const bool d = (i % 2 == 0);
				if(!m.reserved(6, i))
				{
					m.set(6, i, d);
					m.mark_reserved(6, i);
				}
				if(!m.reserved(i, 6))
				{
					m.set(i, 6, d);
					m.mark_reserved(i, 6);
				}
			}
		}

		// The one module that is always dark, at (4*version + 9, 8).
		void draw_dark_module(matrix& m, int version)
		{
			const int row = 4 * version + 9;
			m.set(row, 8, true);
			m.mark_reserved(row, 8);
		}

		// The 18-bit version-information value: 6 version bits (MSB first,
		// bits 17-12) extended by their BCH(18,6) remainder (bits 11-0).
		// Generator 0x1F25 (13 bits, degree 12: x^12+x^11+x^10+x^9+x^8+x^5+
		// x^2+1) — verified by computing all of versions 7-10 with this
		// routine and checking the result against thonky.com's published
		// version-information strings (the same reference already used for
		// the alignment-centre table): version 7 -> 000111110010010100,
		// version 8 -> 001000010110111100, version 9 -> 001001101010011001,
		// version 10 -> 001010010011010011 — all four matched exactly.
		// Unlike format information, there is no final XOR mask here.
		std::uint32_t version_information(int version)
		{
			constexpr std::uint32_t generator = 0b1111100100101u; // 0x1F25
			const std::uint32_t     data      = static_cast<std::uint32_t>(version) << 12;
			std::uint32_t           remainder = data;
			for(int i = 17; i >= 12; --i)
			{
				if(remainder & (1u << i))
				{
					remainder ^= generator << (i - 12);
				}
			}
			return data | remainder;
		}

		// Versions 7 and up carry the version number itself as two 18-bit
		// blocks: a 6-column x 3-row block above the bottom-left finder
		// (rows n-11..n-9, columns 0-5) and its transpose, a 3-column x
		// 6-row block left of the top-right finder (rows 0-5, columns
		// n-11..n-9). Bit-index layout verified against thonky.com's
		// diagrams for both blocks: in the first block bit = column*3+row;
		// in the second (transposed) block bit = row*3+column. Bit 0 is
		// the LSB (the last BCH remainder bit); bit 17 is the MSB (the
		// first version-number bit).
		void draw_version_info(matrix& m, int version)
		{
			if(version < 7)
			{
				return;
			}
			const std::uint32_t bits = version_information(version);
			const int           n    = m.size();

			for(int c = 0; c < 6; ++c)
			{
				for(int r = 0; r < 3; ++r)
				{
					const bool dark = ((bits >> (c * 3 + r)) & 1u) != 0;
					m.set(n - 11 + r, c, dark);
					m.mark_reserved(n - 11 + r, c);
				}
			}
			for(int r = 0; r < 6; ++r)
			{
				for(int c = 0; c < 3; ++c)
				{
					const bool dark = ((bits >> (r * 3 + c)) & 1u) != 0;
					m.set(r, n - 11 + c, dark);
					m.mark_reserved(r, n - 11 + c);
				}
			}
		}

		// Reserves the two format-information areas without writing them:
		// their value depends on the mask, which Task 4 chooses.
		void reserve_format_info(matrix& m)
		{
			const int n = m.size();
			for(int c = 0; c <= 8; ++c)
			{
				if(c == 6)
					continue;
				m.mark_reserved(8, c);
			}
			for(int r = 0; r <= 8; ++r)
			{
				if(r == 6)
					continue;
				m.mark_reserved(r, 8);
			}
			for(int c = n - 8; c <= n - 1; ++c)
			{
				m.mark_reserved(8, c);
			}
			for(int r = n - 7; r <= n - 1; ++r)
			{
				m.mark_reserved(r, 8);
			}
		}

		// The zigzag data walk: two-module-wide column pairs, right to
		// left, column 6 (the vertical timing pattern) skipped entirely
		// rather than merely treated as reserved. Within a column pair the
		// walk runs upward then downward alternately (upward first, at the
		// bottom-right corner), visiting the right module of the pair
		// before the left one at each row, and skipping every reserved
		// module. The walk always visits every non-reserved module,
		// whether or not a codeword bit remains — a version whose data
		// capacity has remainder bits (versions 2-6) still needs those
		// trailing modules written, just not from the codeword stream.
		void place_data(matrix& m, const std::vector<std::uint8_t>& codewords)
		{
			const int         n          = m.size();
			const std::size_t total_bits = codewords.size() * 8;
			std::size_t       bit_index  = 0;
			bool              upward     = true;

			for(int col = n - 1; col > 0; col -= 2)
			{
				if(col == 6)
				{
					--col;
				}
				for(int step = 0; step < n; ++step)
				{
					const int row = upward ? (n - 1 - step) : step;
					for(int c: {col, col - 1})
					{
						if(m.reserved(row, c))
						{
							continue;
						}
						bool bit = false;
						if(bit_index < total_bits)
						{
							const std::uint8_t byte = codewords[bit_index / 8];
							bit                     = ((byte >> (7 - (bit_index % 8))) & 1) != 0;
							++bit_index;
						}
						m.set(row, c, bit);
					}
				}
				upward = !upward;
			}
		}
	} // namespace

	matrix place(const symbol_data& data)
	{
		matrix    m(data.version);
		const int n = m.size();

		draw_finder(m, 0, 0);
		draw_finder(m, 0, n - 7);
		draw_finder(m, n - 7, 0);

		draw_alignment(m, data.version);
		draw_timing(m);
		draw_dark_module(m, data.version);
		draw_version_info(m, data.version);
		reserve_format_info(m);

		place_data(m, data.codewords);

		return m;
	}

	// ----- masking, penalty scoring and format information -------------

	bool mask_applies(int mask, int row, int col)
	{
		switch(mask)
		{
		case 0:
			return (row + col) % 2 == 0;
		case 1:
			return row % 2 == 0;
		case 2:
			return col % 3 == 0;
		case 3:
			return (row + col) % 3 == 0;
		case 4:
			return (row / 2 + col / 3) % 2 == 0;
		case 5:
			return (row * col) % 2 + (row * col) % 3 == 0;
		case 6:
			return ((row * col) % 2 + (row * col) % 3) % 2 == 0;
		case 7:
			return ((row + col) % 2 + (row * col) % 3) % 2 == 0;
		default:
			return false;
		}
	}

	// Rule 1: every run of five or more same-coloured modules in a row or a
	// column scores N1 + (length - 5). Rows and columns are scored
	// independently, so a module in a long run both ways is counted twice —
	// that is the standard's intent, not a double-count bug.
	int penalty_adjacent(const matrix& m)
	{
		constexpr int n1 = 3;
		const int     n  = m.size();

		const auto run_score = [](int length) { return length >= 5 ? n1 + (length - 5) : 0; };

		int score = 0;
		for(int r = 0; r < n; ++r)
		{
			int run = 1;
			for(int c = 1; c < n; ++c)
			{
				if(m.dark(r, c) == m.dark(r, c - 1))
				{
					++run;
				}
				else
				{
					score += run_score(run);
					run = 1;
				}
			}
			score += run_score(run);
		}
		for(int c = 0; c < n; ++c)
		{
			int run = 1;
			for(int r = 1; r < n; ++r)
			{
				if(m.dark(r, c) == m.dark(r - 1, c))
				{
					++run;
				}
				else
				{
					score += run_score(run);
					run = 1;
				}
			}
			score += run_score(run);
		}
		return score;
	}

	// Rule 2: N2 for every 2x2 block of one colour. The standard phrases
	// this as N2 * (m-1) * (n-1) for each solid m x n block, which is the
	// same number as counting overlapping 2x2 squares one at a time.
	int penalty_blocks(const matrix& m)
	{
		constexpr int n2 = 3;
		const int     n  = m.size();

		int score = 0;
		for(int r = 0; r + 1 < n; ++r)
		{
			for(int c = 0; c + 1 < n; ++c)
			{
				const bool v = m.dark(r, c);
				if(m.dark(r, c + 1) == v && m.dark(r + 1, c) == v && m.dark(r + 1, c + 1) == v)
				{
					score += n2;
				}
			}
		}
		return score;
	}

	// Rule 3: N3 for each occurrence, in a row or a column, of the 1:1:3:1:1
	// dark/light ratio (1011101) with four light modules on one side — the
	// sequence a decoder can mistake for a finder pattern. Both orientations
	// are searched, and a run of light long enough to satisfy both scores
	// both.
	//
	// INTERPRETATION, and the one judgement call in this file. ISO/IEC
	// 18004 Table 11 says the ratio pattern must be "preceded or followed
	// by light area 4 modules wide", and is silent on whether the quiet
	// zone outside the symbol counts as that light area. This
	// implementation says no: all eleven modules must lie inside the
	// symbol. Nayuki's qrcodegen says yes, treating each row and column as
	// bounded by an infinite light border.
	//
	// The difference is real and measurable — on the eleven-module test
	// row used by this file's rule 3 test, which begins at column 0, the
	// bordered reading scores 80 (the symbol edge supplies a second light
	// margin) where this one scores 40 — but it can only ever change WHICH
	// mask is chosen, never whether the resulting symbol is valid. A
	// suboptimal mask is a slightly less robust symbol, not a broken one.
	// Both readings are in wide use; segno, python-qrcode and qrcodegen
	// pick three different masks for the same input for exactly this kind
	// of reason. Symbols produced here were decoded back successfully with
	// OpenCV's QRCodeDetector across versions 1, 2, 6 and 7.
	int penalty_finderlike(const matrix& m)
	{
		constexpr int  n3 = 40;
		constexpr bool forward[11]{true, false, true, true, true, false, true, false, false, false, false};
		constexpr bool backward[11]{false, false, false, false, true, false, true, true, true, false, true};

		const int n = m.size();
		if(n < 11)
		{
			return 0;
		}

		int score = 0;
		for(int i = 0; i < n; ++i)
		{
			for(int start = 0; start + 11 <= n; ++start)
			{
				bool row_forward  = true;
				bool row_backward = true;
				bool col_forward  = true;
				bool col_backward = true;
				for(int k = 0; k < 11; ++k)
				{
					const bool row_module = m.dark(i, start + k);
					const bool col_module = m.dark(start + k, i);
					if(row_module != forward[k])
						row_forward = false;
					if(row_module != backward[k])
						row_backward = false;
					if(col_module != forward[k])
						col_forward = false;
					if(col_module != backward[k])
						col_backward = false;
				}
				score += (row_forward + row_backward + col_forward + col_backward) * n3;
			}
		}
		return score;
	}

	// Rule 4: N4 for each 5% the proportion of dark modules departs from
	// 50%. Computed in exact integer arithmetic rather than through a
	// truncated integer percentage:
	//
	//     k = floor(|100*dark/total - 50| / 5) = floor(|20*dark - 10*total| / total)
	//
	// so an all-light symbol is a full 50 points off, ten steps of five,
	// k = 10.
	//
	// INTERPRETATION, the second of the two. Nayuki's qrcodegen instead
	// computes the smallest k with (45-5k)% <= dark/total <= (55+5k)%,
	// which scores an all-light symbol 90 rather than 100 — his k saturates
	// at 9, this one reaches 10. The two agree everywhere except when the
	// dark proportion lands exactly on a multiple of 5 percentage points.
	// As with rule 3, the only thing this can change is which mask wins.
	int penalty_balance(const matrix& m)
	{
		constexpr int n4 = 10;
		const int     n  = m.size();

		int dark = 0;
		for(int r = 0; r < n; ++r)
		{
			for(int c = 0; c < n; ++c)
			{
				if(m.dark(r, c))
				{
					++dark;
				}
			}
		}
		const int total = n * n;
		const int k     = std::abs(20 * dark - 10 * total) / total;
		return n4 * k;
	}

	namespace
	{
		// The 15-bit format information for error-correction level M and a
		// given mask. 5 data bits — 00 for level M, then the 3 mask bits —
		// shifted up by 10 and extended with their BCH(15,5) remainder, the
		// whole then XORed with a fixed constant so that the all-zero data
		// word does not produce an all-zero string.
		//
		// Generator 0b10100110111 (x^10+x^8+x^5+x^4+x^2+x+1) and mask
		// constant 0b101010000010010, both taken from Wikipedia's "QR code"
		// article, which names the code a "(15,5) triple error-correcting
		// BCH code". Computing all 32 (level, mask) pairs with these two
		// constants reproduces thonky.com's published format-string table
		// exactly, and yields a code whose minimum pairwise Hamming
		// distance is 7 — the defining property of a triple-error-correcting
		// BCH(15,5) code, which a wrong generator would not give.
		//
		// Unlike version information, format information DOES take this
		// final XOR.
		constexpr std::uint32_t format_generator = 0b10100110111u;
		constexpr std::uint32_t format_xor_mask  = 0b101010000010010u;
		constexpr std::uint32_t ec_level_m_bits  = 0b00u; // L=01, M=00, Q=11, H=10

		std::uint32_t format_information(int mask)
		{
			const std::uint32_t data      = ((ec_level_m_bits << 3) | static_cast<std::uint32_t>(mask)) << 10;
			std::uint32_t       remainder = data;
			for(int i = 14; i >= 10; --i)
			{
				if(remainder & (1u << i))
				{
					remainder ^= format_generator << (i - 10);
				}
			}
			return (data | remainder) ^ format_xor_mask;
		}

		// Where format-information bit `bit` lives, `bit` counting from the
		// MOST significant bit (0) to the least (14), as the published
		// placement diagrams number them.
		//
		// Top-left copy: along row 8 rightwards from column 0, skipping
		// column 6 (the timing pattern), then up column 8 from row 8,
		// skipping row 6.
		std::pair<int, int> format_position_primary(int bit)
		{
			if(bit <= 5)
				return {8, bit};
			if(bit == 6)
				return {8, 7};
			if(bit == 7)
				return {8, 8};
			if(bit == 8)
				return {7, 8};
			return {14 - bit, 8}; // bit 9 -> (5, 8) ... bit 14 -> (0, 8)
		}

		// Split copy: up column 8 from the bottom edge for the first seven
		// bits — stopping short of the always-dark module at (size-8, 8) —
		// then along row 8 rightwards to the right edge for the other eight.
		std::pair<int, int> format_position_secondary(int bit, int size)
		{
			if(bit <= 6)
				return {size - 1 - bit, 8};
			return {8, size - 15 + bit}; // bit 7 -> (8, size-8) ... bit 14 -> (8, size-1)
		}

		void write_format_info(matrix& m, int mask)
		{
			const std::uint32_t bits = format_information(mask);
			const int           n    = m.size();
			for(int bit = 0; bit < 15; ++bit)
			{
				const bool dark     = ((bits >> (14 - bit)) & 1u) != 0;
				const auto [pr, pc] = format_position_primary(bit);
				const auto [sr, sc] = format_position_secondary(bit, n);
				m.set(pr, pc, dark);
				m.set(sr, sc, dark);
			}
		}

		void apply_mask(matrix& m, int mask)
		{
			const int n = m.size();
			for(int r = 0; r < n; ++r)
			{
				for(int c = 0; c < n; ++c)
				{
					if(!m.reserved(r, c) && mask_applies(mask, r, c))
					{
						m.set(r, c, !m.dark(r, c));
					}
				}
			}
		}
	} // namespace

	bool format_bit_primary(const matrix& m, int bit)
	{
		const auto [r, c] = format_position_primary(bit);
		return m.dark(r, c);
	}

	bool format_bit_secondary(const matrix& m, int bit)
	{
		const auto [r, c] = format_position_secondary(bit, m.size());
		return m.dark(r, c);
	}

	matrix finalize(const symbol_data& data)
	{
		const matrix base = place(data);

		matrix best       = base;
		int    best_score = 0;
		bool   have_best  = false;

		for(int mask = 0; mask < 8; ++mask)
		{
			matrix candidate = base;
			apply_mask(candidate, mask);
			// The format bits are part of the symbol being scored: they are
			// written before the penalty rules look at it, not after.
			write_format_info(candidate, mask);

			const int score = penalty_adjacent(candidate) + penalty_blocks(candidate) + penalty_finderlike(candidate) +
			                  penalty_balance(candidate);

			// Strictly less: a tie leaves the earlier, lower-numbered mask
			// in place, as the standard requires.
			if(!have_best || score < best_score)
			{
				best       = candidate;
				best_score = score;
				have_best  = true;
			}
		}
		return best;
	}

	namespace detail
	{
		std::uint32_t version_information_for_testing(int version)
		{
			return version_information(version);
		}

		std::uint32_t format_information_for_testing(int mask)
		{
			return format_information(mask);
		}

		int mask_from_format_for_testing(const matrix& m)
		{
			std::uint32_t bits = 0;
			for(int bit = 0; bit < 15; ++bit)
			{
				bits = (bits << 1) | (format_bit_primary(m, bit) ? 1u : 0u);
			}
			for(int mask = 0; mask < 8; ++mask)
			{
				if(format_information(mask) == bits)
				{
					return mask;
				}
			}
			return -1;
		}
	} // namespace detail
} // namespace qr
