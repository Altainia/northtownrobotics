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
	constexpr int modules_for(int version)
	{
		return 17 + 4 * version;
	}

	std::expected<symbol_data, encode_error> encode(const std::string& text);

	namespace detail
	{
		// Exposed only so the two hardest parts of encode() — the 16-bit
		// character-count field and the block interleave — can be pinned
		// directly by tests, independent of each other and of the rest of
		// the pipeline. See test_qr_encoder.cpp: the byte-mode bit stream
		// alone (this function) and the interleave alone
		// (interleave_for_testing) are each easy to get right in isolation
		// and easy to break silently once composed through encode(), where
		// a single-block input like "hi" makes interleaving the identity
		// function and hides a broken one.

		// The pre-interleave data codewords for `text` at `version`: mode
		// indicator, character-count field (8 bits for versions 1-9, 16
		// bits for version 10), payload bytes, terminator, and pad
		// codewords up to that version's data capacity.
		std::vector<std::uint8_t> build_data_codewords_for_testing(const std::string& text, int version);

		// Total data codewords (both groups) for `version` — the length
		// `data` must be to pass to interleave_for_testing.
		int data_codewords_for_testing(int version);

		// Splits `data` into `version`'s blocks, computes each block's EC
		// codewords, and interleaves both into final symbol order. `data`
		// must be exactly data_codewords_for_testing(version) long.
		std::vector<std::uint8_t> interleave_for_testing(int version, const std::vector<std::uint8_t>& data);
	} // namespace detail
} // namespace qr
