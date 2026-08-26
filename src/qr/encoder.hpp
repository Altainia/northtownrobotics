#pragma once

#include <cstdint>
#include <expected>
#include <string>
#include <vector>

namespace qr
{
	// Versions 1-10 at error-correction level M, byte mode. Deliberately not
	// all 40 versions and not all four EC levels: this encoder has one
	// caller, and every extra row is table data with no test behind it.
	inline constexpr int min_version = 1;
	inline constexpr int max_version = 10;

	enum class encode_error
	{
		// The only way to fail. Never truncate and never grow past
		// max_version instead: a truncated URL still scans, into a broken
		// link, and the person holding the phone cannot tell.
		too_long,
	};

	struct symbol_data
	{
		int                       version{0};
		std::vector<std::uint8_t> codewords; // data and EC, interleaved
	};

	// Modules per side for a version: 17 + 4v.
	constexpr int modules_for(int version) { return 17 + 4 * version; }

	std::expected<symbol_data, encode_error> encode(const std::string& text);
} // namespace qr
