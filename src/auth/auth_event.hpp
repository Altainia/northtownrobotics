#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <string>

// An administrative act. Rows reference people by id and NEVER by name, so
// deleting an account removes the person's name from the database completely
// while leaving the history of what was done intact. A deleted user renders as
// auth::removed_member_name — see auth/display_name.hpp, which is the one
// place that string is spelled.
//
// event_type is drawn from a fixed vocabulary: created, claimed,
// claim_reissued, password_changed, role_changed, deleted, reset_requested,
// and since the Google link (spec 2026-12-08-google-sign-in) google_linked,
// google_unlinked, password_set, password_removed and signed_in_google, the
// one sign-in that is recorded: a password sign-in is not.
// Failed sign-ins go to the server log, not here — this is an audit trail of
// administrative acts and must not grow with traffic.
//
// claim_reissued is the reason this list is worth keeping honest: re-issuing
// a claim link is the password-reset path, and a fresh link is a complete
// takeover of the account it names, so it has to be as visible in the trail
// as a role change or a deletion. It is deliberately distinct from
// password_changed — nobody's password has changed yet at the moment a link
// is minted, and conflating "someone was handed the ability to set a
// password" with "a password was set" would make the trail read as though
// the target had done something they have not.
//
// reset_requested is distinct from claim_reissued for the same reason:
// mint_claim_token() already records claim_reissued for the token itself,
// with actor_id 0 because the request came from an unauthenticated web
// form, not a signed-in actor. reset_requested is the second, separate row
// begin_password_reset() writes alongside it — "somebody asked for a reset
// on this account" is worth seeing even though it names the same subject
// the claim_reissued row does.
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
