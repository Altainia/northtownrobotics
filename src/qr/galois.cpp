#include "qr/galois.hpp"

#include <array>

namespace qr
{
	namespace
	{
		struct tables
		{
			std::array<std::uint8_t, 256> exp{};
			std::array<std::uint8_t, 256> log{};

			tables()
			{
				int x = 1;
				for(int i = 0; i < 255; ++i)
				{
					exp[static_cast<std::size_t>(i)]                       = static_cast<std::uint8_t>(x);
					log[static_cast<std::size_t>(x)]                       = static_cast<std::uint8_t>(i);
					x <<= 1;
					if(x & 0x100)
					{
						x ^= 0x11D;
					}
				}
				// exp is indexed by a sum of two logs, each at most 254, so
				// the caller can reach 508 — reduced mod 255 before lookup.
				exp[255] = exp[0];
			}
		};

		const tables& field()
		{
			static const tables t;
			return t;
		}

		// The generator polynomial for `degree` EC codewords, as coefficients
		// highest-power-first. Built by multiplying (x - a^i) for i in
		// [0, degree), which is why no polynomial is stored anywhere.
		std::vector<std::uint8_t> generator(std::size_t degree)
		{
			std::vector<std::uint8_t> g{1};
			for(std::size_t i = 0; i < degree; ++i)
			{
				const auto root = field().exp[i % 255];
				std::vector<std::uint8_t> next(g.size() + 1, 0);
				for(std::size_t j = 0; j < g.size(); ++j)
				{
					next[j]     = static_cast<std::uint8_t>(next[j] ^ g[j]);
					next[j + 1] = static_cast<std::uint8_t>(next[j + 1] ^ gf_multiply(g[j], root));
				}
				g = std::move(next);
			}
			return g;
		}
	} // namespace

	std::uint8_t gf_multiply(std::uint8_t a, std::uint8_t b)
	{
		if(a == 0 || b == 0)
		{
			return 0;
		}
		const auto sum = static_cast<std::size_t>(field().log[a]) + static_cast<std::size_t>(field().log[b]);
		return field().exp[sum % 255];
	}

	std::vector<std::uint8_t> ec_codewords(const std::vector<std::uint8_t>& data, std::size_t ec_count)
	{
		const auto g = generator(ec_count);

		// Polynomial division: the remainder IS the error-correction block.
		// The working buffer is the data followed by ec_count zeroes, which
		// is what shifts the message up by the generator's degree.
		std::vector<std::uint8_t> work = data;
		work.resize(data.size() + ec_count, 0);

		for(std::size_t i = 0; i < data.size(); ++i)
		{
			const auto lead = work[i];
			if(lead == 0)
			{
				continue;
			}
			for(std::size_t j = 0; j < g.size(); ++j)
			{
				work[i + j] = static_cast<std::uint8_t>(work[i + j] ^ gf_multiply(g[j], lead));
			}
		}

		return std::vector<std::uint8_t>(work.begin() + static_cast<std::ptrdiff_t>(data.size()), work.end());
	}
} // namespace qr
