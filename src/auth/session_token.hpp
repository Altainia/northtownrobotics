#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// One signed-in browser. token_hash is the SHA-256 of a random value that
// exists in plaintext only in the user's cookie, so a database copy grants no
// sessions.
struct session_token_record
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
