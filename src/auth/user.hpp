#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>
#include <Wt/WDateTime.h>

#include <optional>
#include <string>

// An account.
//
// This used to say there is deliberately no email column: nothing in that
// sub-project sent mail, and an email address is person-identifying data with
// no current use. That reasoning was correct for a sub-project that sent no
// mail. Outbound email is a decision to change it, not a correction of an
// error — hence the two fields below, added by the auth domain's first
// migration rather than by re-seeding.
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

	// Optional, and never prompted for. Most members of this team are minors;
	// an email address is a choice they make, and an account without one is
	// fully functional forever.
	//
	// Empty means no address, exactly as an empty password_hash means no
	// password. A null email_verified_at means the address is not verified,
	// and UNVERIFIED IS TREATED EXACTLY AS ABSENT by every sender: a claim
	// link is a complete account takeover, so mailing one to an address
	// nobody proved they hold would hand the account over.
	std::string   email;
	Wt::WDateTime email_verified_at;

	// The edit_attendance grant (attendance spec §1): a per-person
	// permission, independent of role, given and removed by an admin through
	// user_db::set_attendance_editor. Honoured only while the role is coach or
	// admin (auth::may_hold_attendance_grant), and cleared by change_role when
	// the role becomes anything else. Added by the auth domain's version-3
	// migration.
	bool          attendance_editor{false};

	// The upload_photos and draft_content grants (drafts spec §1): per-person,
	// given through user_db::set_photo_uploader / set_content_drafter,
	// honoured only for a student, mentor or parent
	// (auth::may_hold_content_grant), and cleared by change_role otherwise.
	// Added by the auth domain's version-6 migration.
	bool          photo_uploader{false};
	bool          content_drafter{false};

	// The Dates and times setting (attendance display spec, "The setting"),
	// added by the auth domain's version-4 migration. clock_24h is an integer,
	// 1 for the 24-hour clock and anything else the 12-hour default;
	// date_order is display::to_slug's text ("browser", "month", "day",
	// "year"), legible to whoever reads the database by hand, and anything
	// unknown reads as "browser".
	int           clock_24h{0};
	std::string   date_order{"browser"};

	// The display name's key (auth/display_name_rules.hpp): the normalized
	// name with ASCII letters lower-cased, under a unique index, so two
	// accounts can never hold names that differ only in case. Written with
	// display_name, always, by user_db; never read for display.
	std::string   display_name_key;

	// The change_own_name grant: held by every account unless someone
	// holding manage_users removed it (user_db::set_name_self_service).
	bool          name_self_service{true};

	// The create_tasks grant (user_db::set_task_creator), honoured only for a
	// student or mentor (auth::may_hold_task_grant), and cleared by
	// change_role otherwise.
	bool          task_creator{false};

	// The Google link (spec 2026-12-08-google-sign-in), added by the auth
	// domain's version-8 migration. google_sub is Google's permanent account
	// id: NULL when unlinked, never empty, unique among the rows that have
	// one (idx_auth_user_google_sub). google_email is only shown, refreshed
	// at each Google sign-in, empty when unlinked. Both tier 2. Written only
	// by user_db; ask has_usable_credential, not these.
	std::optional<std::string> google_sub;
	std::string                google_email;

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, username, "username");
		Wt::Dbo::field(a, display_name, "display_name");
		Wt::Dbo::field(a, password_hash, "password_hash");
		Wt::Dbo::field(a, role_name, "role_name");
		Wt::Dbo::field(a, created_at, "created_at");
		Wt::Dbo::field(a, email, "email");
		Wt::Dbo::field(a, email_verified_at, "email_verified_at");
		Wt::Dbo::field(a, attendance_editor, "attendance_editor");
		Wt::Dbo::field(a, photo_uploader, "photo_uploader");
		Wt::Dbo::field(a, content_drafter, "content_drafter");
		Wt::Dbo::field(a, clock_24h, "clock_24h");
		Wt::Dbo::field(a, date_order, "date_order");
		Wt::Dbo::field(a, display_name_key, "display_name_key");
		Wt::Dbo::field(a, name_self_service, "name_self_service");
		Wt::Dbo::field(a, task_creator, "task_creator");
		Wt::Dbo::field(a, google_sub, "google_sub");
		Wt::Dbo::field(a, google_email, "google_email");
	}
};
