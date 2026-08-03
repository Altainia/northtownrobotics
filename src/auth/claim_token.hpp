#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// A single-use invitation to finish setting up an account. Same hashing rule as
// session tokens: the raw value is printed or shown once and never stored.
//
// The row is deleted when a credential is actually established, not when the
// link is opened — so opening the link and abandoning it does not burn it.
struct claim_token_record
{
	std::string   token_hash;
	long long     user_id{0};
	Wt::WDateTime expires_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, token_hash, "token_hash");
		Wt::Dbo::field(a, user_id, "user_id");
		Wt::Dbo::field(a, expires_at, "expires_at");
	}
};
