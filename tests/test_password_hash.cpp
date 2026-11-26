// auth::hash_password — every stored password hash gets its own random salt.
//
// Until this existed the claim path called BCryptHashFunction::compute with an
// empty salt, and Wt pads a short salt with 'A's: every account on the site
// shared the one salt "OSD/OSD/OSD/OSD/OSD/OO", so two members with the same
// password had the same hash and a stolen database could be attacked all at
// once.
#include "auth/password_hash.hpp"

#include <Wt/Auth/HashFunction.h>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

namespace
{
	// "$2y$12$" then 22 characters of salt, then 31 of hash.
	std::string salt_of(const std::string& hash)
	{
		REQUIRE(hash.size() == 60);
		return hash.substr(7, 22);
	}

	// What an empty or all-'A' salt encodes to: the value every hash shared.
	constexpr const char* padded_salt = "OSD/OSD/OSD/OSD/OSD/OO";

	const Wt::Auth::BCryptHashFunction bcrypt{12};
} // namespace

TEST_CASE("hash_password: a $2y$ cost-12 hash that Wt's verify accepts", "[password_hash]")
{
	const auto hash = auth::hash_password("correct horse battery");
	CHECK(hash.starts_with("$2y$12$"));
	CHECK(bcrypt.verify("correct horse battery", "", hash));
	CHECK_FALSE(bcrypt.verify("correct horse batterz", "", hash));
}

TEST_CASE("hash_password: the same password never gets the same salt or hash", "[password_hash]")
{
	std::set<std::string> salts;
	std::set<std::string> hashes;
	for(int i = 0; i < 8; ++i)
	{
		const auto hash = auth::hash_password("same password");
		salts.insert(salt_of(hash));
		hashes.insert(hash);
	}
	CHECK(salts.size() == 8);
	CHECK(hashes.size() == 8);
	CHECK_FALSE(salts.contains(padded_salt));
}

TEST_CASE("hash_password_with_salt: a zero byte does not end the salt", "[password_hash]")
{
	// The strncpy bug, pinned: two salts that differ only after a zero byte
	// must give different hashes, and an all-zero salt must not collapse to
	// the padded one.
	auth::salt_bytes a{};
	auth::salt_bytes b{};
	b[15] = 1;
	const auto with_a = auth::hash_password_with_salt("pw-for-salt-test", a);
	const auto with_b = auth::hash_password_with_salt("pw-for-salt-test", b);
	CHECK(salt_of(with_a) != salt_of(with_b));
	CHECK(salt_of(with_a) != padded_salt);
	CHECK(bcrypt.verify("pw-for-salt-test", "", with_a));
	CHECK(bcrypt.verify("pw-for-salt-test", "", with_b));
}

TEST_CASE("a hash Wt's compute made still verifies", "[password_hash]")
{
	// Every hash already stored was made this way; changing how new ones are
	// made must not lock anyone out.
	const auto old_hash = bcrypt.compute("an existing password", "");
	CHECK(bcrypt.verify("an existing password", "", old_hash));
}
