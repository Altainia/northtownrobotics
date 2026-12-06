#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// One change to an account's display name: who made it, from what, to what,
// and when (accounts names and task grant spec, "The name history"). Shown in
// Manage to someone holding manage_users, newest first.
//
// Unlike auth_event, a row holds names: the subject's own, old and new. So it
// is the subject's, and goes with the account (user_db::remove_user). The
// actor is an id only (0 for the system), as in auth_event, so a row on
// someone else's history keeps nothing of the actor once they are gone.
struct display_name_change_record
{
	long long     subject_id{0};
	long long     actor_id{0};
	std::string   old_name;
	std::string   new_name;
	Wt::WDateTime changed_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, subject_id, "subject_id");
		Wt::Dbo::field(a, actor_id, "actor_id");
		Wt::Dbo::field(a, old_name, "old_name");
		Wt::Dbo::field(a, new_name, "new_name");
		Wt::Dbo::field(a, changed_at, "changed_at");
	}
};
