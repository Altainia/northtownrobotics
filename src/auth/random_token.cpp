#include "auth/random_token.hpp"

#include <openssl/rand.h>

#include <array>
#include <stdexcept>

namespace auth
{
	std::string to_hex(const unsigned char* bytes, std::size_t length)
	{
		static constexpr std::array<char, 16> digits{'0', '1', '2', '3', '4', '5', '6', '7',
		                                             '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'};

		std::string out;
		out.reserve(length * 2);
		for(std::size_t i = 0; i < length; ++i)
		{
			out.push_back(digits[bytes[i] >> 4]);
			out.push_back(digits[bytes[i] & 0x0F]);
		}
		return out;
	}

	// Throwing on failure is correct: a token generated from a failed RNG call
	// would be predictable, and returning one silently is worse than not
	// serving.
	std::string random_token_hex()
	{
		std::array<unsigned char, 32> bytes{};
		if(RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1)
		{
			throw std::runtime_error{"auth: RAND_bytes failed; refusing to mint a predictable token"};
		}
		return to_hex(bytes.data(), bytes.size());
	}
} // namespace auth
