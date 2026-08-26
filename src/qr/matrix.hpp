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
		std::size_t index(int row, int col) const { return static_cast<std::size_t>(row) * static_cast<std::size_t>(size_) + static_cast<std::size_t>(col); }

		int               size_;
		std::vector<bool> dark_;
		std::vector<bool> reserved_;
		std::vector<bool> written_;
	};

	// Draws every function pattern and places the data/EC codewords around
	// them by the standard zigzag walk. The result is UNMASKED — Task 4
	// chooses and applies one of the eight mask patterns on top of this.
	matrix place(const symbol_data& data);

	namespace detail
	{
		// The 18-bit version-information value for versions 7-10: the
		// 6-bit version number (bits 17-12) followed by its BCH(18,6)
		// remainder (bits 11-0), generator 0x1F25, no final XOR mask.
		// Exposed so a known version's bits can be pinned directly against
		// a published value, independent of where place() draws them.
		std::uint32_t version_information_for_testing(int version);
	} // namespace detail
} // namespace qr
