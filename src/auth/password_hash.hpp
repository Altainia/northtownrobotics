#pragma once

#include <array>
#include <string>

namespace auth
{
	using salt_bytes = std::array<unsigned char, 16>;

	// The bcrypt (cost 12, "$2y$") hash stored for a password, under a fresh
	// random salt. Every password hash this site stores goes through here.
	// Throws std::runtime_error if the random source or the hash fails,
	// rather than storing anything predictable.
	//
	// Not Wt::Auth::BCryptHashFunction::compute: it takes the salt as a C
	// string and copies it with strncpy, so it stops at the first zero byte
	// and pads the rest with 'A's — an empty salt, which this site passed
	// until hash_password existed, gave every account the same salt. This
	// hashes through libxcrypt (crypt_gensalt_rn / crypt_rn), which takes the
	// salt as bytes with an explicit length. Checking a password stays with
	// BCryptHashFunction::verify, which reads the salt back out of the hash.
	std::string hash_password(const std::string& password);

	// The same, under a salt the caller supplies. For tests.
	std::string hash_password_with_salt(const std::string& password, const salt_bytes& salt);

	// True for a hash stored before hash_password existed: bcrypt under the
	// one salt every such hash shared. authenticate() replaces it on the next
	// correct sign-in, the only time the password is seen again.
	bool has_shared_salt(const std::string& hash);

	// Sixteen bytes (128 bits) from OpenSSL's CSPRNG, RAND_bytes. Every byte
	// value is used as drawn, zero included.
	salt_bytes random_salt();
} // namespace auth
