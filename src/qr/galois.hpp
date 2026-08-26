#pragma once

#include <cstdint>
#include <vector>

namespace qr
{
	// GF(256) with the QR standard's primitive polynomial x^8+x^4+x^3+x^2+1
	// (0x11D). Everything here is derived at first use, not transcribed:
	// a typed-in 256-entry table is 256 chances to make a silent error, and
	// the loop that generates it is four lines.
	std::uint8_t gf_multiply(std::uint8_t a, std::uint8_t b);

	// Reed-Solomon error-correction codewords for one block of data.
	//
	// `ec_count` comes from the version/EC-level tables in encoder.hpp — it
	// is not derivable from the data length. The generator polynomial for
	// that degree is computed here rather than stored.
	std::vector<std::uint8_t> ec_codewords(const std::vector<std::uint8_t>& data, std::size_t ec_count);
} // namespace qr
