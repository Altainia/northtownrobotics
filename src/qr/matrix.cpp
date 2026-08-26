#include "qr/matrix.hpp"

#include <algorithm>
#include <cstdlib>

namespace qr
{
	matrix::matrix(int version)
	  : size_(modules_for(version))
	  , dark_(static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_), false)
	  , reserved_(static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_), false)
	  , written_(static_cast<std::size_t>(size_) * static_cast<std::size_t>(size_), false)
	{
	}

	void matrix::set(int row, int col, bool value)
	{
		const std::size_t i = index(row, col);
		dark_[i]            = value;
		written_[i]         = true;
	}

	void matrix::mark_reserved(int row, int col, bool value) { reserved_[index(row, col)] = value; }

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
					if(r == first && c == first) continue; // collides with the top-left finder
					if(r == first && c == last) continue;  // collides with the top-right finder
					if(r == last && c == first) continue;  // collides with the bottom-left finder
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
			const std::uint32_t     data       = static_cast<std::uint32_t>(version) << 12;
			std::uint32_t           remainder  = data;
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
				if(c == 6) continue;
				m.mark_reserved(8, c);
			}
			for(int r = 0; r <= 8; ++r)
			{
				if(r == 6) continue;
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
							bit                      = ((byte >> (7 - (bit_index % 8))) & 1) != 0;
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
		matrix m(data.version);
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

	namespace detail
	{
		std::uint32_t version_information_for_testing(int version) { return version_information(version); }
	} // namespace detail
} // namespace qr
