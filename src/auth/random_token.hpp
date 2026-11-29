#pragma once

#include <cstddef>
#include <string>

namespace auth
{
	// Lowercase hex, two characters a byte.
	std::string to_hex(const unsigned char* bytes, std::size_t length);

	// 32 bytes of CSPRNG output, hex-encoded to 64 lowercase characters: every
	// token user_db mints, and the browser id (session_cookie.hpp). Its own
	// file so the cookie code can mint one without linking the auth store.
	// Throws rather than return a predictable value.
	std::string random_token_hex();
} // namespace auth
