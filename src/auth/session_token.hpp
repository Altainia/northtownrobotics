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
	// The browser id cookie of the browser that signed in (change-password
	// spec, addendum): it groups one browser's rows, so a password change
	// keeps them all and a Sign out ends them all. Empty for a row made
	// before auth migration version 5, or by a session that had none; an
	// empty id never matches another. It signs nobody in, but it is not
	// harmless: a row carrying the changing browser's id survives a password
	// change (see session_cookie.hpp and docs/known-issues.md).
	std::string   browser_id;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, token_hash, "token_hash");
		Wt::Dbo::field(a, user_id, "user_id");
		Wt::Dbo::field(a, expires_at, "expires_at");
		Wt::Dbo::field(a, browser_id, "browser_id");
	}
};
