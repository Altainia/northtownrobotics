#include "qr/encoder.hpp"

#include <algorithm>
#include <iterator>
#include <optional>
#include <stdexcept>

#include "qr/galois.hpp"

namespace qr
{
	namespace
	{
		struct version_spec
		{
			int total_codewords; // data + EC
			int ec_per_block;
			int group1_blocks;
			int group1_data_cw;
			int group2_blocks; // 0 when there is no second group
			int group2_data_cw;
		};

		// Index 0 is version 1. Error-correction level M throughout.
		// Verified against the ISO/IEC 18004 Annex table (as reproduced by
		// thonky.com's QR tutorial): every row here matches that published
		// reference exactly, version 1 through version 10, EC level M.
		constexpr version_spec specs[]{
		  {26, 10, 1, 16, 0, 0},   // v1
		  {44, 16, 1, 28, 0, 0},   // v2
		  {70, 26, 1, 44, 0, 0},   // v3
		  {100, 18, 2, 32, 0, 0},  // v4
		  {134, 24, 2, 43, 0, 0},  // v5
		  {172, 16, 4, 27, 0, 0},  // v6
		  {196, 18, 4, 31, 0, 0},  // v7
		  {242, 22, 2, 38, 2, 39}, // v8
		  {292, 22, 3, 36, 2, 37}, // v9
		  {346, 26, 4, 43, 1, 44}, // v10
		};
		static_assert(std::size(specs) == max_version);

		const version_spec& spec_for(int version)
		{
			return specs[version - 1];
		}

		// Total data codewords (both groups) for a version — derived from the
		// spec rather than typed in separately, so a capacity figure can
		// never drift from the table it comes from.
		int data_codewords(int version)
		{
			const version_spec& s = spec_for(version);
			return s.group1_blocks * s.group1_data_cw + s.group2_blocks * s.group2_data_cw;
		}

		// Character-count field width: 8 bits for versions 1-9, 16 bits from
		// version 10 up. A real discontinuity in the standard, not a
		// rounding convenience.
		int count_bits_for(int version)
		{
			return version <= 9 ? 8 : 16;
		}

		// How many bits of the symbol's data capacity are left for the byte
		// payload once the 4-bit mode indicator and the character-count
		// field are subtracted.
		int capacity_bits(int version)
		{
			return data_codewords(version) * 8 - 4 - count_bits_for(version);
		}

		// Smallest version 1-10 whose byte-mode capacity holds `text`, or
		// nullopt if even version 10 cannot.
		std::optional<int> pick_version(std::size_t text_size)
		{
			for(int v = min_version; v <= max_version; ++v)
			{
				if(static_cast<long long>(text_size) * 8 <= capacity_bits(v))
				{
					return v;
				}
			}
			return std::nullopt;
		}

		// A plain bit sink: append() pushes bits MSB-first within each byte,
		// matching the QR bitstream's own convention.
		class bit_writer
		{
		public:
			void append(std::uint32_t value, int bit_count)
			{
				for(int i = bit_count - 1; i >= 0; --i)
				{
					const bool bit = (value >> i) & 1u;
					if(current_bits == 0)
					{
						bytes.push_back(0);
					}
					if(bit)
					{
						bytes.back() |= static_cast<std::uint8_t>(1u << (7 - current_bits));
					}
					current_bits = (current_bits + 1) % 8;
				}
			}

			// Bits currently occupying the last (partial) byte, 0 if the
			// stream is currently byte-aligned.
			int bits_in_last_byte() const { return current_bits; }

			std::vector<std::uint8_t> take() { return std::move(bytes); }

		private:
			std::vector<std::uint8_t> bytes;
			int                       current_bits{0};
		};

		std::vector<std::uint8_t> build_data_codewords(const std::string& text, int version)
		{
			bit_writer writer;
			writer.append(0b0100, 4); // byte mode
			writer.append(static_cast<std::uint32_t>(text.size()), count_bits_for(version));
			for(unsigned char c: text)
			{
				writer.append(c, 8);
			}

			// Terminator: up to four 0 bits, but never past the data
			// capacity.
			const int total_capacity_bits         = data_codewords(version) * 8;
			const int used_bits_before_terminator = 4 + count_bits_for(version) + static_cast<int>(text.size()) * 8;
			const int terminator_bits             = std::min(4, total_capacity_bits - used_bits_before_terminator);
			if(terminator_bits > 0)
			{
				writer.append(0, terminator_bits);
			}

			// Zero-pad to a byte boundary.
			if(writer.bits_in_last_byte() != 0)
			{
				writer.append(0, 8 - writer.bits_in_last_byte());
			}

			std::vector<std::uint8_t> data = writer.take();

			// Pad codewords, alternating 0xEC / 0x11, until the data
			// capacity is full.
			const int target    = data_codewords(version);
			bool      first_pad = true;
			while(static_cast<int>(data.size()) < target)
			{
				data.push_back(first_pad ? 0xEC : 0x11);
				first_pad = !first_pad;
			}
			return data;
		}

		// Split `data` into the version's blocks, computed EC codewords for
		// each, and interleave both into the final symbol order: data
		// codewords by index across all blocks (shorter blocks drop out
		// early), then EC codewords the same way.
		std::vector<std::uint8_t> split_and_interleave(const std::vector<std::uint8_t>& data, const version_spec& s)
		{
			std::vector<std::vector<std::uint8_t>> blocks;
			blocks.reserve(s.group1_blocks + s.group2_blocks);

			std::size_t offset = 0;
			for(int i = 0; i < s.group1_blocks; ++i)
			{
				blocks.emplace_back(data.begin() + static_cast<long>(offset),
				                    data.begin() + static_cast<long>(offset + s.group1_data_cw));
				offset += static_cast<std::size_t>(s.group1_data_cw);
			}
			for(int i = 0; i < s.group2_blocks; ++i)
			{
				blocks.emplace_back(data.begin() + static_cast<long>(offset),
				                    data.begin() + static_cast<long>(offset + s.group2_data_cw));
				offset += static_cast<std::size_t>(s.group2_data_cw);
			}

			std::vector<std::vector<std::uint8_t>> ec_blocks;
			ec_blocks.reserve(blocks.size());
			for(const auto& block: blocks)
			{
				ec_blocks.push_back(ec_codewords(block, static_cast<std::size_t>(s.ec_per_block)));
			}

			std::vector<std::uint8_t> result;
			result.reserve(static_cast<std::size_t>(s.total_codewords));

			const int max_data_len = std::max(s.group1_data_cw, s.group2_data_cw);
			for(int idx = 0; idx < max_data_len; ++idx)
			{
				for(const auto& block: blocks)
				{
					if(idx < static_cast<int>(block.size()))
					{
						result.push_back(block[static_cast<std::size_t>(idx)]);
					}
				}
			}

			for(int idx = 0; idx < s.ec_per_block; ++idx)
			{
				for(const auto& block: ec_blocks)
				{
					if(idx < static_cast<int>(block.size()))
					{
						result.push_back(block[static_cast<std::size_t>(idx)]);
					}
				}
			}

			return result;
		}
	} // namespace

	std::expected<symbol_data, encode_error> encode(const std::string& text)
	{
		const std::optional<int> version = pick_version(text.size());
		if(!version.has_value())
		{
			return std::unexpected{encode_error::too_long};
		}

		const version_spec&             s           = spec_for(*version);
		const std::vector<std::uint8_t> data        = build_data_codewords(text, *version);
		std::vector<std::uint8_t>       interleaved = split_and_interleave(data, s);

		// This is an invariant of this function, not something a caller can
		// trigger: the interleave must exactly fill the version's total
		// codeword count. A mismatch is a bug here, not a too_long refusal
		// — and it must not compile out under -DNDEBUG (the Dockerfile's
		// Release build), the only build that reaches production, so this
		// is a real check rather than assert().
		if(interleaved.size() != static_cast<std::size_t>(s.total_codewords))
		{
			throw std::logic_error{"qr::encode: interleaved codeword count did not match "
			                       "the version's total — a bug in split_and_interleave "
			                       "or build_data_codewords, not a caller error"};
		}

		return symbol_data{*version, std::move(interleaved)};
	}

	namespace detail
	{
		std::vector<std::uint8_t> build_data_codewords_for_testing(const std::string& text, int version)
		{
			return build_data_codewords(text, version);
		}

		int data_codewords_for_testing(int version)
		{
			return data_codewords(version);
		}

		std::vector<std::uint8_t> interleave_for_testing(int version, const std::vector<std::uint8_t>& data)
		{
			return split_and_interleave(data, spec_for(version));
		}
	} // namespace detail
} // namespace qr
