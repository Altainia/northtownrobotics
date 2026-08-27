#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "tasks/attachment_guard.hpp"

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/task_editor.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}
} // namespace

TEST_CASE("the editor loads the task's current values")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-load"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	auto           fields = minimal_task("Mount the chassis");
	fields.description    = "Use the 4-40 screws.";
	const auto id         = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	CHECK(editor.title_value() == "Mount the chassis");
	CHECK(editor.description_value() == "Use the 4-40 screws.");
}

TEST_CASE("a description renders as markdown, with links intact")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-markdown"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	auto           fields = minimal_task("Replicate this part");
	fields.description    = "See [the model](https://grabcad.com/model).";
	const auto id         = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	const auto html = render(editor);
	CHECK(html.find("https://grabcad.com/model") != std::string::npos);
}

TEST_CASE("a stale save is refused, keeps what was typed, and names the conflict")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-conflict"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	// Someone else saves while this editor is open.
	const auto loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, loaded.version, /*actor_id=*/2).has_value());

	editor.set_title_for_test("Mine, carefully typed");
	editor.save_for_test();

	// Refused...
	CHECK(db.find_task(id)->title == "Theirs");
	// ...explained...
	CHECK(editor.summary_text().find("someone else") != std::string::npos);
	// ...and NOTHING the person typed was discarded. A conflict path that
	// drops the user's input has reimplemented the bug at a new address.
	CHECK(editor.title_value() == "Mine, carefully typed");
}

TEST_CASE("saving again after the conflict succeeds")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-retry"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	const auto loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, loaded.version, 2).has_value());

	editor.set_title_for_test("Mine");
	editor.save_for_test();  // refused, and the editor reloads the version
	editor.save_for_test();  // deliberate overwrite

	// Without this the conflict UI could refuse forever and the previous test
	// would still pass.
	CHECK(db.find_task(id)->title == "Mine");
}

TEST_CASE("the conflict panel clears once the conflict is resolved")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-conflict-panel"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	const auto loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, loaded.version, 2).has_value());

	editor.set_title_for_test("Mine");
	editor.save_for_test(); // refused: the "What changed" panel gets built

	CHECK(editor.has_conflict_detail());

	editor.save_for_test(); // deliberate overwrite: succeeds this time

	// The panel's whole job is to explain a CURRENT conflict. Left standing
	// after a later save resolves it, it would describe a conflict that no
	// longer exists — an assertion about the state of the row that is now
	// false.
	CHECK_FALSE(editor.has_conflict_detail());
}

TEST_CASE("the history panel lists every event")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-history"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Tracked"), 1);

	const auto loaded = db.find_task(id).value();
	tasks::update_fields edit;
	edit.title = "Renamed";
	REQUIRE(db.update_task(id, edit, loaded.version, 1).has_value());

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	const auto html = render(editor);
	CHECK(html.find("Tracked") != std::string::npos);
	CHECK(html.find("Renamed") != std::string::npos);
}

TEST_CASE("the history panel names each event in words, never its stored token")
{
	// The timeline used to print event_type raw, so a takedown read
	// "attachment_removed (actor 3)" — a database value on a screen a coach
	// reads, and the one event here somebody may have asked for and will be
	// shown the record of.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-history-labels"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Tracked"), 1);

	const tasks::accepted_attachment photo{"jpeg", "bytes", "photo.jpg"};
	REQUIRE(db.add_attachment(id, 1, photo, "") != 0);
	// No file on disk: the unlink is best-effort and a missing file is not
	// an error, and this case is about what the timeline SAYS.
	REQUIRE(db.remove_attachment(db.all_attachments().front().id, 1, "", /*allow_archived=*/false,
	                             std::filesystem::temp_directory_path()).row_removed);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	const auto html = render(editor);
	CHECK(html.find("Attachment removed") != std::string::npos);
	CHECK(html.find("attachment_removed") == std::string::npos);
	// And the events that were already there read as words too.
	CHECK(html.find("Created") != std::string::npos);
}

TEST_CASE("a member who may not edit details, and holds none of the assignment "
          "toggles either, gets a read-only view")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-readonly"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Locked"), 1);

	auto settings                        = db.settings();
	settings.allow_member_edit_details   = false;
	settings.allow_self_assign_unassigned = false;
	settings.allow_self_assign_assigned   = false;
	settings.allow_abandon                = false;
	REQUIRE(db.update_settings(settings, 1) == 4); // all four toggles this test cares about changed

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), 9, users};

	CHECK_FALSE(editor.has_save_control());
}

TEST_CASE("a member with only self_assign_unassigned still gets a Save control")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-save-control-assign-only"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Unassigned so far"), 1);

	auto settings                      = db.settings();
	settings.allow_member_edit_details = false; // the ONLY toggle left true is self_assign_unassigned
	settings.allow_self_assign_assigned = false;
	settings.allow_abandon              = false;
	REQUIRE(db.update_settings(settings, 1) == 3); // edit_details, self_assign_assigned, abandon

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), 9, users};

	// edit_details is false, so the read-only fields notice applies, but a
	// member who can still self-assign must not be left with no way to act
	// at all — that would silently void the very permission this task wires
	// up.
	CHECK(editor.has_save_control());
}

TEST_CASE("a member may self-assign to an unassigned task when self_assign_unassigned allows it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-self-assign-unassigned"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto member = users.create_user("riley", "Riley Chen", auth::role::student, 0);
	REQUIRE(member.has_value());

	const auto id = db.create_task(minimal_task("Wire the drivetrain"), member->user_id);
	REQUIRE(db.find_task(id)->assignee_ids.empty());

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), member->user_id, users};

	editor.set_assignee_checked_for_test(member->user_id, true);
	editor.save_for_test();

	CHECK(db.find_task(id)->assignee_ids == std::vector<long long>{member->user_id});
}

TEST_CASE("self-assigning to an unassigned task is refused once the toggle is off, "
          "even though the checkbox was rendered enabled")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-self-assign-unassigned-refused"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto member = users.create_user("riley", "Riley Chen", auth::role::student, 0);
	REQUIRE(member.has_value());

	const auto id = db.create_task(minimal_task("Wire the drivetrain"), member->user_id);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), member->user_id, users};

	// The coach tightens the toggle AFTER this editor was rendered — the
	// form still shows the checkbox enabled, but save() must re-derive
	// permissions from the database's CURRENT settings, never m_permissions.
	auto settings                         = db.settings();
	settings.allow_self_assign_unassigned = false;
	REQUIRE(db.update_settings(settings, member->user_id) == 1);

	editor.set_assignee_checked_for_test(member->user_id, true);
	editor.save_for_test();

	CHECK(db.find_task(id)->assignee_ids.empty());
	CHECK(editor.summary_text().find("permitted") != std::string::npos);
}

TEST_CASE("abandon governs a member removing themselves")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-abandon"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto member = users.create_user("riley", "Riley Chen", auth::role::student, 0);
	REQUIRE(member.has_value());

	auto fields         = minimal_task("Wire the drivetrain");
	fields.assignee_ids = {member->user_id};
	const auto id       = db.create_task(fields, member->user_id);

	auto settings        = db.settings();
	settings.allow_abandon = false;
	REQUIRE(db.update_settings(settings, member->user_id) == 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), member->user_id, users};

	editor.set_assignee_checked_for_test(member->user_id, false);
	editor.save_for_test();

	// Refused: allow_abandon is off, so removing yourself is not permitted,
	// even though the checkbox itself is not disabled by the "reassign"
	// rule (that rule never applies to the viewer's own id).
	CHECK(db.find_task(id)->assignee_ids == std::vector<long long>{member->user_id});
}

TEST_CASE("reassigning someone else requires reassign, which a member never holds, "
          "even with every self-assign toggle and abandon left on")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-reassign-refused"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto viewer = users.create_user("viewer", "Viewer Vee", auth::role::student, 0);
	REQUIRE(viewer.has_value());
	const auto other_a = users.create_user("othera", "Other A", auth::role::student, 0);
	REQUIRE(other_a.has_value());
	const auto other_b = users.create_user("otherb", "Other B", auth::role::student, 0);
	REQUIRE(other_b.has_value());

	// otherA is already assigned; every member toggle (self_assign_*,
	// abandon) is left at its default true — only reassign is at stake, and
	// permissions.cpp hardcodes that false for anyone without manage_tasks,
	// with no settings toggle able to grant it.
	auto fields         = minimal_task("Wire the drivetrain");
	fields.assignee_ids = {other_a->user_id};
	const auto id       = db.create_task(fields, viewer->user_id);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), viewer->user_id, users};

	// The viewer tries to ALSO assign otherB — someone who is not
	// themselves, which only `reassign` governs.
	editor.set_assignee_checked_for_test(other_b->user_id, true);
	editor.save_for_test();

	CHECK(db.find_task(id)->assignee_ids == std::vector<long long>{other_a->user_id});
	CHECK(editor.summary_text().find("permitted") != std::string::npos);
}

// Task 8b fix round 1, Finding 1: a stale save's SECOND attempt (the
// deliberate overwrite) must re-check edit_details/reassign against what is
// actually in the database now, not against the row as it stood when the
// form was first opened. Before the fix, only m_loaded_version advanced on
// the stale branch; title/description/type/dates/assignees stayed at their
// ORIGINAL load-time values, so a save whose typed fields happened to still
// match the ORIGINAL row sailed through edit_details and reassign entirely
// — even though the overwrite it was about to perform would replace a
// DIFFERENTLY changed current row. This is the reviewer's concrete
// scenario: a member holding only self_assign_unassigned could revert a
// concurrent coach rename and drop a concurrently-assigned classmate,
// without edit_details or reassign ever being asked about.
TEST_CASE("a stale save's second attempt still needs edit_details/reassign "
          "against what is in the database now, not the form's original load")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-stale-overwrite-permission"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto coach = users.create_user("coach", "Coach Cee", auth::role::coach, 0);
	REQUIRE(coach.has_value());
	const auto student = users.create_user("student", "Sam Student", auth::role::student, coach->user_id);
	REQUIRE(student.has_value());
	const auto other_student =
	  users.create_user("otherstudent", "Other Student", auth::role::student, coach->user_id);
	REQUIRE(other_student.has_value());

	// The viewer holds ONLY self_assign_unassigned — every other toggle a
	// member could act through is off, and reassign is never a member's at
	// any toggle setting (permissions.cpp).
	auto settings                       = db.settings();
	settings.allow_member_edit_details  = false;
	settings.allow_self_assign_assigned = false;
	settings.allow_abandon              = false;
	REQUIRE(db.update_settings(settings, coach->user_id) == 3);

	const auto id = db.create_task(minimal_task("Original"), coach->user_id);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), student->user_id, users};

	// The student ticks their own box — permitted by self_assign_unassigned,
	// since nobody was assigned when this form loaded.
	editor.set_assignee_checked_for_test(student->user_id, true);

	// Meanwhile, a coach renames the task AND assigns a different student —
	// both while this editor is still open.
	const auto        loaded_for_coach = db.find_task(id).value();
	tasks::update_fields coach_write;
	coach_write.title        = "Renamed by the coach";
	coach_write.assignee_ids = {other_student->user_id};
	REQUIRE(db.update_task(id, coach_write, loaded_for_coach.version, coach->user_id).has_value());

	editor.save_for_test(); // refused: stale. The editor reloads the version
	                        // AND (the fix) the rest of the loaded snapshot.
	editor.save_for_test(); // the deliberate overwrite attempt

	// Refused — the student's typed title ("Original") differs from what is
	// NOW in the database ("Renamed by the coach"), which needs
	// edit_details; the student's checked assignees ({student}) differ from
	// what is NOW assigned ({otherStudent}), which needs self_assign_assigned
	// (someone else is now assigned) or reassign (to drop otherStudent) —
	// the student holds none of the three. Nothing the coach did survives
	// being silently discarded.
	CHECK(db.find_task(id)->title == "Renamed by the coach");
	CHECK(db.find_task(id)->assignee_ids == std::vector<long long>{other_student->user_id});
	CHECK(editor.summary_text().find("permitted") != std::string::npos);
}

TEST_CASE("a coach may reassign anyone, added or removed, in the same save")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-coach-reassign"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto coach = users.create_user("coach", "Coach Cee", auth::role::coach, 0);
	REQUIRE(coach.has_value());
	const auto other_a = users.create_user("othera", "Other A", auth::role::student, coach->user_id);
	REQUIRE(other_a.has_value());
	const auto other_b = users.create_user("otherb", "Other B", auth::role::student, coach->user_id);
	REQUIRE(other_b.has_value());

	auto fields         = minimal_task("Wire the drivetrain");
	fields.assignee_ids = {other_a->user_id};
	const auto id       = db.create_task(fields, coach->user_id);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), coach->user_id, users};

	editor.set_assignee_checked_for_test(other_a->user_id, false);
	editor.set_assignee_checked_for_test(other_b->user_id, true);
	editor.save_for_test();

	CHECK(db.find_task(id)->assignee_ids == std::vector<long long>{other_b->user_id});
}

TEST_CASE("a removed account's assignment history renders 'a removed member', never a stored name")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-removed-assignee"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto member = users.create_user("rchen", "Riley Chen", auth::role::student, admin->user_id);
	REQUIRE(member.has_value());

	auto fields         = minimal_task("Solder the wiring harness");
	fields.assignee_ids = {member->user_id};
	const auto id       = db.create_task(fields, admin->user_id);

	// Unassign, so there is a field_change row recording the id, then remove
	// the account entirely — the row must still be legible afterwards.
	tasks::update_fields unassign;
	unassign.title = "Solder the wiring harness";
	const auto loaded = db.find_task(id).value();
	REQUIRE(db.update_task(id, unassign, loaded.version, admin->user_id).has_value());

	REQUIRE(users.remove_user(member->user_id, admin->user_id) == auth::admin_error::none);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), admin->user_id, users};

	const auto html = render(editor);
	CHECK(html.find("a removed member") != std::string::npos);
	CHECK(html.find("Riley Chen") == std::string::npos);
}

TEST_CASE("a non-empty date this build cannot parse is refused with a field error, "
          "not silently discarded")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-date-validation"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	auto fields        = minimal_task("Order bearings");
	fields.start_date  = Wt::WDate{2026, 3, 1};
	const auto id      = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	editor.set_start_date_for_test("next Friday");
	editor.save_for_test();

	// The save must be refused entirely — a fallback that silently treated
	// this as "no date" would have cleared the stored date rather than
	// leaving it exactly as it was, which is the observable signature of
	// the defect this test exists to catch.
	CHECK(db.find_task(id)->start_date.toString("yyyy-MM-dd").toUTF8() == "2026-03-01");
	CHECK(editor.summary_text().find("Check the fields") != std::string::npos);
}

TEST_CASE("an empty date is accepted as 'no date', not a parse failure")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-date-empty"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	auto fields       = minimal_task("Order bearings");
	fields.start_date = Wt::WDate{2026, 3, 1};
	const auto id     = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1, users};

	editor.set_start_date_for_test("");
	editor.save_for_test();

	CHECK_FALSE(db.find_task(id)->start_date.isValid());
	CHECK(editor.summary_text().empty());
}

TEST_CASE("the Watch toggle reflects watch_for and flips it on press, via the explicit path")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-watch"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	// The creator is auto-watched on create (task_db.cpp's
	// consider_auto_watch, respecting the default watch_on_create
	// preference) — so this editor's own viewer starts out watching
	// without this test ever calling set_watching itself.
	const auto id = db.create_task(minimal_task("Wire the drivetrain"), 7);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), 7, users};

	CHECK(editor.watching_for_test());

	editor.press_watch_for_test();
	CHECK_FALSE(editor.watching_for_test());
	// The EXPLICIT path: a stored false, not a deleted row — see
	// set_watching's own comment for why that is what makes the opt-out
	// survive the next auto-watch trigger.
	CHECK(db.watch_for(7, id).value == tasks::watch_state::kind::explicitly_off);

	editor.press_watch_for_test();
	CHECK(editor.watching_for_test());
}

// ── Archiving ─────────────────────────────────────────────────────────────

TEST_CASE("a member gets no archive control, at any toggle setting")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-member"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis"), 1);

	// Every toggle at its most permissive default: archive_tasks is still
	// false, because no toggle can grant it — permissions.cpp says so.
	const auto held = auth::capabilities_for(auth::role::student);
	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};

	CHECK_FALSE(editor.has_archive_control());
}

TEST_CASE("a coach gets an archive control labelled for the task's current state")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-label"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id    = db.create_task(minimal_task("Chassis"), 1);
	const auto     held  = auth::capabilities_for(auth::role::coach);

	{
		tasks::task_editor live{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
		REQUIRE(live.has_archive_control());
		CHECK(live.archive_button_text() == "Archive this task");
	}

	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	tasks::task_editor archived{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	CHECK(archived.archive_button_text() == "Unarchive this task");
}

TEST_CASE("pressing archive archives the task and relabels the control")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-press"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Chassis"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	editor.press_archive_for_test();

	CHECK(db.find_task(id).value().is_archived);
	CHECK(editor.archive_button_text() == "Unarchive this task");

	// And back again, on the SAME editor — which is only possible if the
	// successful write advanced the version this form carries. A form left
	// holding its pre-archive version would refuse its own next press as
	// stale, against a row nobody else touched.
	editor.press_archive_for_test();
	CHECK_FALSE(db.find_task(id).value().is_archived);
	CHECK(editor.archive_button_text() == "Archive this task");
}

TEST_CASE("a stale archive is refused and names the conflict")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-stale"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Original"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};

	// Someone else edits the row while this editor sits open.
	const auto loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title        = "Theirs";
	theirs.description  = loaded.description;
	theirs.type_id      = loaded.type_id;
	theirs.start_date   = loaded.start_date;
	theirs.end_date     = loaded.end_date;
	theirs.assignee_ids = loaded.assignee_ids;
	REQUIRE(db.update_task(id, theirs, loaded.version, /*actor_id=*/2).has_value());

	editor.press_archive_for_test();

	// Refused, and the row is untouched.
	CHECK_FALSE(db.find_task(id).value().is_archived);
	CHECK(db.find_task(id).value().title == "Theirs");
	// The same conflict surface a refused Save raises — not a second,
	// parallel one that could drift from it.
	CHECK(editor.has_conflict_detail());
	CHECK(editor.summary_text().find("someone else changed it") != std::string::npos);
}

TEST_CASE("pressing archive again after a refusal is a deliberate overwrite that succeeds")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-retry"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Original"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};

	const auto loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title        = "Theirs";
	theirs.description  = loaded.description;
	theirs.type_id      = loaded.type_id;
	theirs.start_date   = loaded.start_date;
	theirs.end_date     = loaded.end_date;
	theirs.assignee_ids = loaded.assignee_ids;
	REQUIRE(db.update_task(id, theirs, loaded.version, 2).has_value());

	editor.press_archive_for_test();
	REQUIRE_FALSE(db.find_task(id).value().is_archived);

	// The refusal advanced this form to what is in the database now, so a
	// second press acts on their version deliberately rather than refusing
	// forever.
	editor.press_archive_for_test();
	CHECK(db.find_task(id).value().is_archived);
}

TEST_CASE("archiving re-derives permissions at write time, not from the rendered ones")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-write-time"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis"), 1);

	// A permissions struct claiming archive_tasks, handed to an editor whose
	// CAPABILITIES are a student's. The button renders from what this widget
	// was built with; the write must re-derive from the capabilities and
	// refuse. This is the same trap save() documents — a form must never act
	// on a permission its session does not actually hold.
	auto claimed          = tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings());
	claimed.archive_tasks = true;

	tasks::task_editor editor{db, id, claimed, auth::capabilities_for(auth::role::student), 1, users};
	REQUIRE(editor.has_archive_control());
	REQUIRE(editor.archive_enabled_for_test());

	editor.press_archive_for_test();

	CHECK_FALSE(db.find_task(id).value().is_archived);

	// And the button stops offering. It is disabled rather than removed --
	// removing it would mean rebuilding the form, which reloads the archive
	// reason box from the database and discards whatever was typed there --
	// but it no longer advertises an act that can now only ever be refused.
	// Left enabled, this button invites the identical click and the identical
	// message for as long as the page stays open.
	CHECK(editor.has_archive_control());
	CHECK_FALSE(editor.archive_enabled_for_test());
}

// ── An archived task's editor is read-only ────────────────────────────────

TEST_CASE("an archived task's editor offers no Save and says why")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-frozen"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);
	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};

	// A coach who would otherwise hold every permission there is.
	CHECK_FALSE(editor.has_save_control());
	CHECK(render(editor).find("archived") != std::string::npos);
	// Unarchive stays reachable, or the freeze is a one-way door.
	CHECK(editor.has_archive_control());
	CHECK(editor.archive_button_text() == "Unarchive this task");
}

TEST_CASE("an archived task's editor disables its fields")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-frozen-fields"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);
	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};

	CHECK_FALSE(editor.title_enabled_for_test());
}

TEST_CASE("a save attempted on an archived task is refused and says so")
{
	// The control is gone, so a person cannot reach this — but save() must
	// still refuse rather than depend on the button's absence. The data
	// layer refuses too; this is the editor telling the truth about it.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-frozen-save"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Original"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	editor.set_title_for_test("Edited");

	// Archived out from under the open form, by someone else.
	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 2).has_value());

	editor.save_for_test();

	CHECK(db.find_task(id).value().title == "Original");
	CHECK(editor.summary_text().find("archived") != std::string::npos);
}

// ── The archiving reason ──────────────────────────────────────────────────

TEST_CASE("a reason given at archive time is posted as a comment, before the archive")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-reason"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 7, users};
	editor.set_archive_reason_for_test("Superseded by the new jig.");
	editor.press_archive_for_test();

	REQUIRE(db.find_task(id).value().is_archived);

	const auto comments = db.comments_for(id);
	REQUIRE(comments.size() == 1);
	CHECK(comments.front().body == "Superseded by the new jig.");
	// Attributed to the archiver, not to the system.
	CHECK(comments.front().author_id == 7);

	// Posted BEFORE the flag flipped — which is not merely cosmetic: an
	// archived task refuses comments, so a reason written afterwards could
	// not have been stored at all.
	const auto events = db.events_for(id);
	REQUIRE_FALSE(events.empty());
	CHECK(events.back().event_type == "archived");
	CHECK(comments.front().created_at <= events.back().occurred_at);
}

TEST_CASE("no reason given posts no comment")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-no-reason"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	editor.press_archive_for_test();

	REQUIRE(db.find_task(id).value().is_archived);
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("a whitespace-only reason posts no comment")
{
	// is_blank is post_comment's own rule; the editor must not manufacture a
	// comment that the data layer would refuse anyway and then report the
	// refusal as a failed archive.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-blank-reason"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	editor.set_archive_reason_for_test("   ");
	editor.press_archive_for_test();

	REQUIRE(db.find_task(id).value().is_archived);
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("unarchiving takes no reason and posts no comment")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-unarchive-reason"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);
	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	// No reason field is built on an archived task: there is nothing to
	// explain about restoring one, and the field's own label would be wrong.
	CHECK_FALSE(editor.has_archive_reason_control());

	editor.press_archive_for_test();
	CHECK_FALSE(db.find_task(id).value().is_archived);
	CHECK(db.comments_for(id).empty());
}

TEST_CASE("archiving in place freezes the open form, without a reload")
{
	// The defect the e2e unarchive test caught: toggle_archive used to
	// relabel its own button and nothing else, so the notice, the disabled
	// fields, the Save button and the comment thread's forms all went on
	// describing the task's PREVIOUS state until the person reloaded.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-in-place"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	REQUIRE(editor.has_save_control());
	REQUIRE(editor.title_enabled_for_test());

	editor.press_archive_for_test();

	CHECK_FALSE(editor.has_save_control());
	CHECK_FALSE(editor.title_enabled_for_test());
	CHECK(render(editor).find("archived") != std::string::npos);
}

TEST_CASE("unarchiving in place thaws the open form, without a reload")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-unarchive-in-place"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Retired jig"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);
	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	tasks::task_editor editor{db, id, tasks::permissions_for(held, db.settings()), held, 1, users};
	REQUIRE_FALSE(editor.has_save_control());

	editor.press_archive_for_test();

	CHECK(editor.has_save_control());
	CHECK(editor.title_enabled_for_test());
	// And the reason field is back, because the button now offers Archive
	// again — it is built only on a live task.
	CHECK(editor.has_archive_reason_control());
}
