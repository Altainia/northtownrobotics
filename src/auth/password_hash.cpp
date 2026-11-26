#include "auth/password_hash.hpp"

#include <crypt.h>
#include <openssl/rand.h>

#include <memory>
#include <stdexcept>
#include <string_view>

namespace auth
{
	namespace
	{
		constexpr unsigned long bcrypt_cost = 12;
	} // namespace

	salt_bytes random_salt()
	{
		salt_bytes salt{};
		if(RAND_bytes(salt.data(), static_cast<int>(salt.size())) != 1)
		{
			throw std::runtime_error{"auth: RAND_bytes failed; refusing to hash under a predictable salt"};
		}
		return salt;
	}

	std::string hash_password_with_salt(const std::string& password, const salt_bytes& salt)
	{
		char setting[CRYPT_GENSALT_OUTPUT_SIZE];
		if(crypt_gensalt_rn("$2y$", bcrypt_cost, reinterpret_cast<const char*>(salt.data()),
		                    static_cast<int>(salt.size()), setting, sizeof setting) == nullptr)
		{
			throw std::runtime_error{"auth: crypt_gensalt_rn failed"};
		}
		// crypt_data is about 32 KB: on the heap, not a Wt worker's stack.
		const auto  data   = std::make_unique<crypt_data>();
		const char* result = crypt_rn(password.c_str(), setting, data.get(), sizeof *data);
		// libxcrypt reports failure as nullptr or as a string starting with
		// '*', which must never be stored as a hash.
		if(result == nullptr || result[0] == '*')
		{
			throw std::runtime_error{"auth: crypt_rn failed"};
		}
		return result;
	}

	bool has_shared_salt(const std::string& hash)
	{
		// "$2y$12$" (or another cost), then the 22-character salt that an
		// empty salt encodes to.
		constexpr std::string_view shared = "OSD/OSD/OSD/OSD/OSD/OO";
		return hash.size() == 60 && hash.starts_with("$2y$") && hash.substr(7, 22) == shared;
	}

	std::string hash_password(const std::string& password)
	{
		return hash_password_with_salt(password, random_salt());
	}
} // namespace auth
