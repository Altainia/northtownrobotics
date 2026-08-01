#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// An administrative act. Rows reference people by id and NEVER by name, so
// deleting an account removes the person's name from the database completely
// while leaving the history of what was done intact. A deleted user renders as
// "(deleted user)".
//
// event_type is drawn from a fixed vocabulary: created, claimed,
// password_changed, role_changed, deleted. Failed sign-ins go to the server
// log, not here — this is an audit trail of administrative acts and must not
// grow with traffic.
struct auth_event_record
{
	long long     actor_id{0}; // 0 = the system (e.g. --create-admin)
	long long     subject_id{0};
	std::string   event_type;
	Wt::WDateTime occurred_at;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, actor_id, "actor_id");
		Wt::Dbo::field(a, subject_id, "subject_id");
		Wt::Dbo::field(a, event_type, "event_type");
		Wt::Dbo::field(a, occurred_at, "occurred_at");
	}
};
