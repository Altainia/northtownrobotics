#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "qr/encoder.hpp"

namespace qr
{
	// The module grid for one QR symbol. A default-constructed matrix is
	// blank — no function patterns drawn — so Task 4's mask-penalty tests
	// can build a bare matrix{1} and score an all-light 21x21 grid exactly.
	// place() below is what actually draws finder/timing/alignment patterns,
	// the dark module, the reserved format-information areas, and the data
	// codewords, in that order, unmasked.
	class matrix
	{
	public:
		explicit matrix(int version);

		int size() const { return size_; }

		bool dark(int row, int col) const { return dark_[index(row, col)]; }

		// True for any function-pattern module: finder, separator, timing,
		// alignment, the fixed dark module, or a reserved (but not yet
		// written) format-information module. The data-placement walk and
		// Task 4's masking both skip these.
		bool reserved(int row, int col) const { return reserved_[index(row, col)]; }

		// True once set() has touched this module. Exists for exactly one
		// assertion: that place()'s data walk reached every non-reserved
		// module. A walk that terminates early leaves a block of the
		// symbol at its initial (light, unwritten) value, which decodes to
		// garbage — and nothing else would notice.
		bool written(int row, int col) const { return written_[index(row, col)]; }

		// Sets a module's colour and marks it written. place() uses this
		// for every module it draws, function pattern or data; Task 4 uses
		// it to flip data-region bits under a chosen mask.
		void set(int row, int col, bool value);

		// Marks a module as a function pattern, without changing its
		// colour or its written flag. Used by place()'s pattern-drawing
		// helpers; ordinary callers only ever read reserved().
		void mark_reserved(int row, int col, bool value = true);

	private:
		std::size_t index(int row, int col) const
		{
			return static_cast<std::size_t>(row) * static_cast<std::size_t>(size_) + static_cast<std::size_t>(col);
		}

		int               size_;
		std::vector<bool> dark_;
		std::vector<bool> reserved_;
		std::vector<bool> written_;
	};

	// Draws every function pattern and places the data/EC codewords around
	// them by the standard zigzag walk. The result is UNMASKED — Task 4
	// chooses and applies one of the eight mask patterns on top of this.
	matrix place(const symbol_data& data);

	// ----- masking, penalty scoring and format information (Task 4) -----

	// True when mask pattern `mask` (0-7, the standard numbering) flips the
	// module at (row, col). Masking applies to non-reserved modules ONLY —
	// function patterns and the format-information areas are never flipped.
	bool mask_applies(int mask, int row, int col);

	// The four penalty rules of ISO/IEC 18004, scored separately so each
	// can be tested on its own. Composing them first and testing only the
	// total hides a rule that contributes nothing.
	int penalty_adjacent(const matrix& m);   // rule 1, N1 = 3
	int penalty_blocks(const matrix& m);     // rule 2, N2 = 3
	int penalty_finderlike(const matrix& m); // rule 3, N3 = 40
	int penalty_balance(const matrix& m);    // rule 4, N4 = 10

	// place(), then each of the eight masks applied to the non-reserved
	// modules with its own format information written in, scored by the
	// four rules above; the lowest total wins, ties going to the lower
	// mask number. The result is a complete, scannable symbol.
	matrix finalize(const symbol_data& data);

	// The two copies of the 15-bit format information, by bit index. Index
	// 0 is the MOST significant bit, matching the published placement
	// diagrams: in the top-left copy index 0 sits at (8, 0) and index 14 at
	// (0, 8); in the split copy index 0 sits at (size-1, 8) and index 14 at
	// (8, size-1). Both must read the same value — they are written from
	// one computation, so any disagreement is a placement error.
	bool format_bit_primary(const matrix& m, int bit);
	bool format_bit_secondary(const matrix& m, int bit);

	namespace detail
	{
		// The 18-bit version-information value for versions 7-10: the
		// 6-bit version number (bits 17-12) followed by its BCH(18,6)
		// remainder (bits 11-0), generator 0x1F25, no final XOR mask.
		// Exposed so a known version's bits can be pinned directly against
		// a published value, independent of where place() draws them.
		std::uint32_t version_information_for_testing(int version);

		// The 15-bit format-information value for error-correction level M
		// and the given mask: 5 data bits (00 for level M, then the 3 mask
		// bits) extended by BCH(15,5) with generator 0b10100110111, the
		// whole then XORed with 0b101010000010010. Exposed so the value can
		// be pinned against the published table independently of where it
		// is written.
		std::uint32_t format_information_for_testing(int mask);

		// Reads the primary format-information copy back out of a finished
		// symbol and recovers the mask number it names. Returns -1 if the
		// 15 bits are not a valid level-M format string. This is the check
		// that a symbol's format bits agree with the mask actually applied
		// — the two-copies-agree assertion cannot see that, because both
		// copies come from the same (possibly wrong) value.
		int mask_from_format_for_testing(const matrix& m);
	} // namespace detail
} // namespace qr
