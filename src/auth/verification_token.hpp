#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// A single-use link proving control of an email address. Deliberately mirrors
// claim_token_record (src/auth/claim_token.hpp): the same hashing rule — the
// raw value is printed or emailed once and never stored, only its SHA-256 —
// and the same reason for it.
//
// `address` is stored on the token itself, not read back off the account at
// verification time: it is what the link proves control OF. An account's
// email can change between minting and opening a link, and checking the
// account's current address at verify time would let a link minted for one
// address silently verify whatever address happens to be on the account when
// it is opened — proving control of the wrong thing.
struct verification_token_record
{
	std::string   token_hash;
	long long     user_id{0};
	std::string   address;
	Wt::WDateTime expires_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, token_hash, "token_hash");
		Wt::Dbo::field(a, user_id, "user_id");
		Wt::Dbo::field(a, address, "address");
		Wt::Dbo::field(a, expires_at, "expires_at");
	}
};
