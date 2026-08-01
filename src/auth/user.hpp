#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// An account. There is deliberately no email column: nothing in this
// sub-project sends mail, and an email address is person-identifying data with
// no current use. When a second sign-in method arrives, its email lives on that
// method's own row, for display only.
struct user_record
{
	std::string   username;
	std::string   display_name;
	// Empty means no password set. That is a VALID state, not a broken one: an
	// account exists between creation and claim with no credential at all.
	// Ask user_db::has_usable_credential() rather than testing this directly.
	std::string   password_hash;
	// Stored as text, not an integer. The database gets read by hand — it is
	// currently the only way to read a contact submission — and 'mentor' is
	// legible where 2 is not. Unknown values are rejected at read.
	std::string   role_name;
	Wt::WDateTime created_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, username, "username");
		Wt::Dbo::field(a, display_name, "display_name");
		Wt::Dbo::field(a, password_hash, "password_hash");
		Wt::Dbo::field(a, role_name, "role_name");
		Wt::Dbo::field(a, created_at, "created_at");
	}
};
