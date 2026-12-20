#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WStringStream.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "tasks/attachment_guard.hpp"

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/checklist_panel.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "actor_check_fixture.hpp"
#include "tasks_test_fixture.hpp"
#include "md_toolbar_check.hpp"
#include "toast_capture.hpp"
#include "widget_find.hpp"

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

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	CHECK(editor.title_value() == "Mount the chassis");
	CHECK(editor.description_value() == "Use the 4-40 screws.");
}

TEST_CASE("an editable description is a Markdown field with the toolbar")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-markdown"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	auto           fields = minimal_task("Replicate this part");
	fields.description    = "See [the model](https://grabcad.com/model).";
	const auto id         = db.create_task(fields, 1);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	const auto html = render(editor);
	test_support::check_md_toolbar(html, "task-description", "task-editor-description");
	// The text as typed, in the field; the preview is drawn only when asked.
	CHECK(editor.description_value() == "See [the model](https://grabcad.com/model).");
	CHECK(html.find(R"(<a href="https://grabcad.com/model")") == std::string::npos);
}

TEST_CASE("a description someone cannot edit renders as markdown, with links intact")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-markdown-read"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	auto           fields = minimal_task("Replicate this part");
	fields.description    = "See [the model](https://grabcad.com/model).";
	const auto id         = db.create_task(fields, 1);

	auto permissions         = tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings());
	permissions.edit_details = false;
	tasks::task_editor editor{db,
	                          id,
	                          permissions,
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	const auto html = render(editor);
	CHECK(html.find(R"(href="https://grabcad.com/model")") != std::string::npos);
	CHECK(html.find("task-description-toolbar") == std::string::npos);
}

TEST_CASE("a save with the end date before the start date is refused")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-reversed-dates"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Dated"), 1);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	editor.set_start_date_for_test("2026-11-25");
	editor.set_end_date_for_test("2026-11-20");
	editor.save_for_test();

	CHECK_FALSE(db.find_task(id)->start_date.isValid());
	CHECK_FALSE(db.find_task(id)->end_date.isValid());
	CHECK(editor.summary_text().find("could not be saved") != std::string::npos);
}

TEST_CASE("a stale save is refused, keeps what was typed, and names the conflict")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-conflict"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	// Someone else saves while this editor is open.
	const auto           loaded = db.find_task(id).value();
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

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	const auto           loaded = db.find_task(id).value();
	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, loaded.version, 2).has_value());

	editor.set_title_for_test("Mine");
	editor.save_for_test(); // refused, and the editor reloads the version
	editor.save_for_test(); // deliberate overwrite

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

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	const auto           loaded = db.find_task(id).value();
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

TEST_CASE("the Activity lists every event")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-history"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Tracked"), 1);

	const auto           loaded = db.find_task(id).value();
	tasks::update_fields edit;
	edit.title = "Renamed";
	REQUIRE(db.update_task(id, edit, loaded.version, 1).has_value());

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	const auto html = render(editor);
	CHECK(html.find("Tracked") != std::string::npos);
	CHECK(html.find("Renamed") != std::string::npos);
}

TEST_CASE("the Activity names each event in words, never its stored token")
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
	                             std::filesystem::temp_directory_path())
	          .row_removed);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	const auto html = render(editor);
	CHECK(html.find("removed the attachment photo.jpg") != std::string::npos);
	CHECK(html.find("attachment_removed") == std::string::npos);
	// And the events that were already there read as words too.
	CHECK(html.find("created this task") != std::string::npos);
	// The old list is gone: no second History heading, no "(actor 1)".
	CHECK(html.find(">History<") == std::string::npos);
	CHECK(html.find("(actor ") == std::string::npos);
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

	auto settings                         = db.settings();
	settings.allow_member_edit_details    = false;
	settings.allow_self_assign_unassigned = false;
	settings.allow_self_assign_assigned   = false;
	settings.allow_abandon                = false;
	REQUIRE(db.update_settings(settings, 1) == 4); // all four toggles this test cares about changed

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          9,
	                          users};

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

	auto settings                       = db.settings();
	settings.allow_member_edit_details  = false; // the ONLY toggle left true is self_assign_unassigned
	settings.allow_self_assign_assigned = false;
	settings.allow_abandon              = false;
	REQUIRE(db.update_settings(settings, 1) == 3); // edit_details, self_assign_assigned, abandon

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          9,
	                          users};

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

	const auto member = users.create_user("riley", "Riley Chen", auth::role::student, auth::actor::system());
	REQUIRE(member.has_value());

	const auto id = db.create_task(minimal_task("Wire the drivetrain"), member->user_id);
	REQUIRE(db.find_task(id)->assignee_ids.empty());

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          member->user_id,
	                          users};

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

	const auto member = users.create_user("riley", "Riley Chen", auth::role::student, auth::actor::system());
	REQUIRE(member.has_value());

	const auto id = db.create_task(minimal_task("Wire the drivetrain"), member->user_id);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          member->user_id,
	                          users};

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

	const auto member = users.create_user("riley", "Riley Chen", auth::role::student, auth::actor::system());
	REQUIRE(member.has_value());

	auto fields         = minimal_task("Wire the drivetrain");
	fields.assignee_ids = {member->user_id};
	const auto id       = db.create_task(fields, member->user_id);

	auto settings          = db.settings();
	settings.allow_abandon = false;
	REQUIRE(db.update_settings(settings, member->user_id) == 1);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          member->user_id,
	                          users};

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

	const auto viewer = users.create_user("viewer", "Viewer Vee", auth::role::student, auth::actor::system());
	REQUIRE(viewer.has_value());
	const auto other_a = users.create_user("othera", "Other A", auth::role::student, auth::actor::system());
	REQUIRE(other_a.has_value());
	const auto other_b = users.create_user("otherb", "Other B", auth::role::student, auth::actor::system());
	REQUIRE(other_b.has_value());

	// otherA is already assigned; every member toggle (self_assign_*,
	// abandon) is left at its default true — only reassign is at stake, and
	// permissions.cpp hardcodes that false for anyone without manage_tasks,
	// with no settings toggle able to grant it.
	auto fields         = minimal_task("Wire the drivetrain");
	fields.assignee_ids = {other_a->user_id};
	const auto id       = db.create_task(fields, viewer->user_id);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          viewer->user_id,
	                          users};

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

	const auto coach = users.create_user("coach", "Coach Cee", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	const auto student =
	  users.create_user("student", "Sam Student", auth::role::student, auth::actor::user(coach->user_id));
	REQUIRE(student.has_value());
	const auto other_student =
	  users.create_user("otherstudent", "Other Student", auth::role::student, auth::actor::user(coach->user_id));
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

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          student->user_id,
	                          users};

	// The student ticks their own box — permitted by self_assign_unassigned,
	// since nobody was assigned when this form loaded.
	editor.set_assignee_checked_for_test(student->user_id, true);

	// Meanwhile, a coach renames the task AND assigns a different student —
	// both while this editor is still open.
	const auto           loaded_for_coach = db.find_task(id).value();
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

	const auto coach = users.create_user("coach", "Coach Cee", auth::role::coach, auth::actor::system());
	REQUIRE(coach.has_value());
	const auto other_a =
	  users.create_user("othera", "Other A", auth::role::student, auth::actor::user(coach->user_id));
	REQUIRE(other_a.has_value());
	const auto other_b =
	  users.create_user("otherb", "Other B", auth::role::student, auth::actor::user(coach->user_id));
	REQUIRE(other_b.has_value());

	auto fields         = minimal_task("Wire the drivetrain");
	fields.assignee_ids = {other_a->user_id};
	const auto id       = db.create_task(fields, coach->user_id);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          coach->user_id,
	                          users};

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

	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto member =
	  users.create_user("rchen", "Riley Chen", auth::role::student, auth::actor::user(admin->user_id));
	REQUIRE(member.has_value());

	auto fields         = minimal_task("Solder the wiring harness");
	fields.assignee_ids = {member->user_id};
	const auto id       = db.create_task(fields, admin->user_id);

	// Unassign, so there is a field_change row recording the id, then remove
	// the account entirely — the row must still be legible afterwards.
	tasks::update_fields unassign;
	unassign.title    = "Solder the wiring harness";
	const auto loaded = db.find_task(id).value();
	REQUIRE(db.update_task(id, unassign, loaded.version, admin->user_id).has_value());

	REQUIRE(users.remove_user(member->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          admin->user_id,
	                          users};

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

	auto fields       = minimal_task("Order bearings");
	fields.start_date = Wt::WDate{2026, 3, 1};
	const auto id     = db.create_task(fields, 1);

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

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

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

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

	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          7,
	                          users};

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
	const auto         held = auth::capabilities_for(auth::role::student);
	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};

	CHECK_FALSE(editor.has_archive_control());
}

TEST_CASE("a coach gets an archive control labelled for the task's current state")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-archive-label"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id   = db.create_task(minimal_task("Chassis"), 1);
	const auto     held = auth::capabilities_for(auth::role::coach);

	{
		tasks::task_editor live{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
		                        1,  users};
		REQUIRE(live.has_archive_control());
		CHECK(live.archive_button_text() == "Archive this task…");
	}

	REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());

	tasks::task_editor archived{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                            1,  users};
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};
	editor.press_archive_for_test();

	CHECK(db.find_task(id).value().is_archived);
	CHECK(editor.archive_button_text() == "Unarchive this task");

	// And back again, on the SAME editor — which is only possible if the
	// successful write advanced the version this form carries. A form left
	// holding its pre-archive version would refuse its own next press as
	// stale, against a row nobody else touched.
	editor.press_archive_for_test();
	CHECK_FALSE(db.find_task(id).value().is_archived);
	CHECK(editor.archive_button_text() == "Archive this task…");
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};

	// Someone else edits the row while this editor sits open.
	const auto           loaded = db.find_task(id).value();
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};

	const auto           loaded = db.find_task(id).value();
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

	tasks::task_editor editor{db,
	                          id,
	                          claimed,
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          1,
	                          users};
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};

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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};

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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          7,  users};
	editor.open_archive_for_test();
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};
	editor.open_archive_for_test();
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};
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

	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          1,  users};
	REQUIRE_FALSE(editor.has_save_control());

	editor.press_archive_for_test();

	CHECK(editor.has_save_control());
	CHECK(editor.title_enabled_for_test());
	// And the menu offers Archive again, whose popup asks for the reason.
	CHECK(editor.archive_button_text() == "Archive this task…");
}

// ── The task page (layout overhaul, goal 3) ───────────────────────────────

namespace
{
	tasks::task_editor make_coach_editor(tasks::task_db& db, auth::user_db& users, long long id,
	                                     long long viewer = 1)
	{
		const auto held = auth::capabilities_for(auth::role::coach);
		return tasks::task_editor{db,     id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
		                          viewer, users};
	}

	// The opening tag of the element carrying `id`, attributes and all.
	std::string tag_with_id(const std::string& html, const std::string& id)
	{
		const auto at = html.find("id=\"" + id + "\"");
		if(at == std::string::npos)
		{
			return {};
		}
		const auto open  = html.rfind('<', at);
		const auto close = html.find('>', at);
		return html.substr(open, close - open + 1);
	}
} // namespace

TEST_CASE("the heading is the task's title, under a breadcrumb back to the board", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-heading"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	auto editor = make_coach_editor(db, users, id);

	const auto html = render(editor);
	CHECK(html.find("<h1") != std::string::npos);
	CHECK(editor.heading_text() == "Vision pipeline tuning");
	CHECK(html.find("aria-label=\"Breadcrumb\"") != std::string::npos);
	CHECK(editor.breadcrumb_text() == "Task board › Vision pipeline tuning");

	// The heading shows the SAVED title: typing changes the field only.
	editor.set_title_for_test("Vision pipeline, tuned");
	CHECK(editor.heading_text() == "Vision pipeline tuning");
	editor.save_for_test();
	CHECK(editor.heading_text() == "Vision pipeline, tuned");
	CHECK(editor.breadcrumb_text() == "Task board › Vision pipeline, tuned");
}

TEST_CASE("the line under the heading carries the status, the type, the dates and the marks", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-meta"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     type = db.create_type("Programming", "#2e9e6b");
	REQUIRE(type.has_value());
	auto fields       = minimal_task("Vision pipeline tuning");
	fields.status     = tasks::status::in_progress;
	fields.type_id    = *type;
	fields.start_date = Wt::WDate{2026, 11, 9};
	fields.end_date   = Wt::WDate{2026, 12, 18};
	const auto id     = db.create_task(fields, 1);
	const auto other  = db.create_task(minimal_task("Wire the hub"), 1);
	REQUIRE(db.add_blocker(id, other, 1).has_value());

	auto editor = make_coach_editor(db, users, id);

	const auto meta = editor.meta_text_for_test();
	CHECK(meta.find("In progress") != std::string::npos);
	CHECK(meta.find("Programming") != std::string::npos);
	// display::date_range, in the reader's order (month first by default).
	CHECK(meta.find("November 9 to December 18, 2026") != std::string::npos);
	CHECK(meta.find("1 blocker") != std::string::npos);
}

TEST_CASE("the Watch toggle reads Watching ✓ or Watch, and says which with aria-pressed", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-watch"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Wire the drivetrain"), 7);

	auto editor = make_coach_editor(db, users, id, 7);
	REQUIRE(editor.watching_for_test());
	CHECK(editor.watch_button_text() == "Watching ✓");
	CHECK(tag_with_id(render(editor), "watch-toggle").find("aria-pressed=\"true\"") != std::string::npos);

	editor.press_watch_for_test();
	CHECK(editor.watch_button_text() == "Watch");
	CHECK(tag_with_id(render(editor), "watch-toggle").find("aria-pressed=\"false\"") != std::string::npos);
}

TEST_CASE("a press outside closes the ⋯ menu, and its listener is armed only while it is open", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-more-outside"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Outside press"), 1);

	auto editor = make_coach_editor(db, users, id);
	CHECK_FALSE(editor.more_outside_armed_for_test());

	editor.press_more_for_test();
	CHECK(editor.more_menu_open_for_test());
	CHECK(editor.more_outside_armed_for_test());

	// The browser reports a press elsewhere: closed, and nothing still armed.
	editor.more_outside_press_for_test().emit();
	CHECK_FALSE(editor.more_menu_open_for_test());
	CHECK_FALSE(editor.more_outside_armed_for_test());
	// A stale report for a menu already closed is harmless.
	editor.more_outside_press_for_test().emit();
	CHECK_FALSE(editor.more_menu_open_for_test());

	// Its own button closes it again, and disarms.
	editor.press_more_for_test();
	CHECK(editor.more_outside_armed_for_test());
	editor.press_more_for_test();
	CHECK_FALSE(editor.more_menu_open_for_test());
	CHECK_FALSE(editor.more_outside_armed_for_test());

	// Choosing the item closes it, and disarms.
	editor.press_more_for_test();
	editor.open_archive_for_test();
	CHECK_FALSE(editor.more_menu_open_for_test());
	CHECK_FALSE(editor.more_outside_armed_for_test());
}

TEST_CASE("the archive reason box is absent until Archive this task… in the ⋯ menu opens its popup", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-archive-popup"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Retired jig"), 1);

	auto editor = make_coach_editor(db, users, id);
	CHECK_FALSE(editor.has_archive_reason_control());
	CHECK_FALSE(editor.more_menu_open_for_test());
	CHECK(editor.archive_button_text() == "Archive this task…");

	editor.press_more_for_test();
	CHECK(editor.more_menu_open_for_test());

	editor.open_archive_for_test();
	CHECK(editor.archive_dialog_open_for_test());
	CHECK(editor.has_archive_reason_control());

	editor.set_archive_reason_for_test("Superseded.");
	editor.press_archive_for_test();
	CHECK(db.find_task(id)->is_archived);
	CHECK_FALSE(editor.archive_dialog_open_for_test());
	REQUIRE(db.comments_for(id).size() == 1);
}

TEST_CASE("without JavaScript, Archive this task… is a link to the task's archive page", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	temp_db        file{"page-archive-nojs"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Retired jig"), 1);

	auto editor = make_coach_editor(db, users, id);
	editor.press_more_for_test();
	CHECK(tag_with_id(render(editor), "archive-toggle").find("tasks/" + std::to_string(id) + "/archive") !=
	      std::string::npos);
}

TEST_CASE("Status is a select for a viewer who may move cards, and changing it moves the task at once",
          "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-status"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	auto           in_review = minimal_task("Already in review");
	in_review.status         = tasks::status::review;
	const auto first         = db.create_task(in_review, 1);
	const auto id            = db.create_task(minimal_task("Moving"), 1);

	auto editor = make_coach_editor(db, users, id);
	REQUIRE(editor.has_status_select());

	editor.set_status_for_test(tasks::status::review);
	const auto moved = db.find_task(id).value();
	CHECK(moved.task_status == tasks::status::review);
	// The end of that column, as the board's Move puts it.
	CHECK(moved.sort_order > db.find_task(first)->sort_order);
	CHECK(editor.meta_text_for_test().find("Review") != std::string::npos);

	// And a second change on the same page is not refused as stale.
	editor.set_status_for_test(tasks::status::done);
	CHECK(db.find_task(id)->task_status == tasks::status::done);
}

TEST_CASE("a viewer who may not move cards sees the status as text", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-status-text"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id                  = db.create_task(minimal_task("Fixed"), 1);
	auto           settings            = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	const auto         held = auth::capabilities_for(auth::role::student);
	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          9,  users};
	CHECK_FALSE(editor.has_status_select());
	CHECK(editor.status_text_for_test() == "To do");
}

TEST_CASE("a stale status change is refused, said in the status region, and the select reset", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-status-stale"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);

	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, db.find_task(id)->version, 2).has_value());

	editor.set_status_for_test(tasks::status::done);
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
	CHECK(editor.summary_text().find("someone else") != std::string::npos);
	CHECK(editor.status_text_for_test() == "To do");
}

TEST_CASE("a status change is refused once move_cards is revoked, and the select reset", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-status-revoked"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	const auto         held = auth::capabilities_for(auth::role::student);
	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          9,  users};
	REQUIRE(editor.has_status_select());

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	editor.set_status_for_test(tasks::status::done);
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
	CHECK(editor.summary_text().find("no longer permitted") != std::string::npos);
	CHECK(editor.status_text_for_test() == "To do");
}

TEST_CASE("Start and End are date pickers", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-dates"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Dated"), 1);

	auto       editor = make_coach_editor(db, users, id);
	const auto html   = render(editor);
	CHECK(tag_with_id(html, "task-editor-start-date").find("type=\"date\"") != std::string::npos);
	CHECK(tag_with_id(html, "task-editor-end-date").find("type=\"date\"") != std::string::npos);
}

TEST_CASE("assignees are chips with Remove buttons, and Add a person… adds one", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-assignees"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     ava = users.create_user("ava", "Ava Lin", auth::role::student, auth::actor::system());
	const auto     ben = users.create_user("bent", "Ben Tarrow", auth::role::student, auth::actor::system());
	REQUIRE(ava.has_value());
	REQUIRE(ben.has_value());
	auto fields         = minimal_task("Shared");
	fields.assignee_ids = {ava->user_id};
	const auto id       = db.create_task(fields, 1);

	auto       editor = make_coach_editor(db, users, id);
	const auto html   = render(editor);
	CHECK(html.find("Remove Ava Lin") != std::string::npos);
	CHECK(html.find("Add a person") != std::string::npos);

	editor.search_assignees_for_test("ben");
	REQUIRE(editor.assignee_matches_for_test() == std::vector<long long>{ben->user_id});
	editor.set_assignee_checked_for_test(ben->user_id, true);
	CHECK(editor.unsaved_text_for_test() == "Unsaved changes: Assignees.");
	editor.save_for_test();

	auto expected = std::vector<long long>{ava->user_id, ben->user_id};
	std::ranges::sort(expected);
	CHECK(db.find_task(id)->assignee_ids == expected);
}

TEST_CASE("without JavaScript, assignees are a checkbox list inside a closed disclosure", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	temp_db        file{"page-assignees-nojs"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     ava = users.create_user("ava", "Ava Lin", auth::role::student, auth::actor::system());
	REQUIRE(ava.has_value());
	const auto id = db.create_task(minimal_task("Shared"), 1);

	auto       editor = make_coach_editor(db, users, id);
	const auto html   = render(editor);
	const auto at     = html.find("id=\"task-editor-assignees\"");
	REQUIRE(at != std::string::npos);
	const auto details = html.find("<details", at);
	REQUIRE(details != std::string::npos);
	CHECK(html.substr(details, html.find('>', details) - details).find("open") == std::string::npos);
	CHECK(tag_with_id(html, "task-editor-assignees-" + std::to_string(ava->user_id)).find("checkbox") !=
	      std::string::npos);
}

TEST_CASE("the save bar lists the unsaved fields with JavaScript", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-unsaved"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	CHECK(editor.unsaved_text_for_test() == "No unsaved changes.");

	editor.set_title_for_test("Edited");
	editor.set_end_date_for_test("2026-12-18");
	CHECK(editor.unsaved_text_for_test() == "Unsaved changes: Title and End.");
	// The words follow the form's mark in the browser (form_dirty.js): the
	// server names the fields as the dirty words, and the clean words stay.
	const auto line = tag_with_id(render(editor), "task-unsaved");
	CHECK(line.find(R"(data-dirty-for="task-form")") != std::string::npos);
	CHECK(line.find(R"(data-dirty-label="Unsaved changes: Title and End.")") != std::string::npos);
	CHECK(line.find(R"(data-clean-label="No unsaved changes.")") != std::string::npos);

	editor.save_for_test();
	CHECK(editor.unsaved_text_for_test() == "No unsaved changes.");
}

TEST_CASE("Revert changes… asks in the screen's popup, naming the fields, then restores the saved values",
          "[task_page][confirm]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"page-revert"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const auto                  id = db.create_task(minimal_task("Original"), 1);

	// The screen's popup, built with the screen: the editor is handed it.
	ui::confirm_popup  popup{"task-confirm"};
	const auto         held = auth::capabilities_for(auth::role::coach);
	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(held, db.settings()),
	                          held,
	                          fixed_actor(held),
	                          1,
	                          users,
	                          {},
	                          {},
	                          {},
	                          nullptr,
	                          tasks::editor_host::page,
	                          {},
	                          &popup};
	editor.set_title_for_test("Edited");
	editor.set_end_date_for_test("2026-12-18");

	auto* const opener = dynamic_cast<Wt::WPushButton*>(editor.findById("task-revert"));
	REQUIRE(opener != nullptr);
	CHECK(opener->text().toUTF8() == "Revert changes…");
	CHECK(opener->hasStyleClass("button-secondary"));
	CHECK(editor.findById("task-discard") == nullptr);

	opener->clicked().emit(Wt::WMouseEvent{});
	auto* const dialog = dynamic_cast<ui::modal_dialog*>(popup.findById("task-confirm"));
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Revert your changes to Title and End?");
	auto* const keep   = dynamic_cast<Wt::WPushButton*>(popup.findById("task-revert-safe"));
	auto* const revert = dynamic_cast<Wt::WPushButton*>(popup.findById("task-revert-action"));
	REQUIRE(keep != nullptr);
	REQUIRE(revert != nullptr);
	CHECK(keep->text().toUTF8() == "Keep changes");
	CHECK_FALSE(keep->hasStyleClass("button-destructive"));
	CHECK(revert->text().toUTF8() == "Revert changes");
	CHECK(revert->hasStyleClass("button-destructive"));
	// Nothing put back by asking.
	CHECK(editor.title_value() == "Edited");

	// Keep changes keeps them.
	keep->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(dialog->is_open());
	CHECK(editor.title_value() == "Edited");
	CHECK(editor.unsaved_text_for_test() == "Unsaved changes: Title and End.");

	// Revert changes puts back what was saved.
	opener->clicked().emit(Wt::WMouseEvent{});
	dynamic_cast<Wt::WPushButton*>(popup.findById("task-revert-action"))->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(dialog->is_open());
	CHECK(editor.title_value() == "Original");
	CHECK(editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK(toasts.said() == "Your changes were reverted.");
	CHECK(db.find_task(id)->title == "Original");
}

TEST_CASE("without JavaScript the save bar is a plain Save", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	temp_db        file{"page-plain-save"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	CHECK(editor.has_save_control());
	CHECK(editor.unsaved_text_for_test().empty());
	CHECK(render(editor).find("task-revert") == std::string::npos);
}

TEST_CASE("a stale save shows the conflict panel just above the save bar, typed values intact", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-conflict"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);

	tasks::update_fields theirs;
	theirs.title = "Theirs";
	REQUIRE(db.update_task(id, theirs, db.find_task(id)->version, 2).has_value());

	editor.set_title_for_test("Mine");
	editor.save_for_test();

	REQUIRE(editor.has_conflict_detail());
	CHECK(editor.title_value() == "Mine");
	const auto html     = render(editor);
	const auto conflict = html.find("What changed");
	const auto bar      = html.find("id=\"task-save-bar\"");
	REQUIRE(conflict != std::string::npos);
	REQUIRE(bar != std::string::npos);
	CHECK(conflict < bar);
	// Nothing but the panel between the two: it sits just above the bar.
	CHECK(html.find("comment-thread", conflict) > bar);
}

TEST_CASE("a member without edit_details or any assignment toggle sees the fields read-only and no save bar",
          "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-readonly"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Locked"), 1);

	auto settings                         = db.settings();
	settings.allow_member_edit_details    = false;
	settings.allow_self_assign_unassigned = false;
	settings.allow_self_assign_assigned   = false;
	settings.allow_abandon                = false;
	REQUIRE(db.update_settings(settings, 1) == 4);

	const auto         held = auth::capabilities_for(auth::role::student);
	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          9,  users};

	CHECK_FALSE(editor.title_enabled_for_test());
	CHECK_FALSE(editor.has_save_control());
	CHECK(render(editor).find("task-save-bar") == std::string::npos);
	CHECK(render(editor).find("Add a person") == std::string::npos);
}

TEST_CASE("the Activity slot holds the feed, and nothing follows it in the section", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-activity"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	REQUIRE(editor.activity_host() != nullptr);
	CHECK(editor.activity_host()->count() == 1);
	const auto feed = render(*editor.activity_host());
	CHECK(feed.find("created this task") != std::string::npos);
	CHECK(feed.find("id=\"comment-post\"") != std::string::npos);
	CHECK(feed.find("id=\"attachment-file\"") != std::string::npos);
	// The host is the section's last child: nothing of the old lists after it.
	auto* const section = dynamic_cast<Wt::WContainerWidget*>(editor.activity_host()->parent());
	REQUIRE(section != nullptr);
	CHECK(section->widget(section->count() - 1) == editor.activity_host());
	CHECK(render(editor).find("task-history") == std::string::npos);
}

TEST_CASE("a Status move shows in the Activity without a reload", "[task_page][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-activity-move"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	CHECK(render(*editor.activity_host()).find("moved this to Review") == std::string::npos);
	editor.set_status_for_test(tasks::status::review);
	CHECK(render(*editor.activity_host()).find("moved this to Review") != std::string::npos);
}

TEST_CASE("a save shows in the Activity without a reload", "[task_page][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-activity-save"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	editor.set_title_for_test("Renamed here");
	editor.save_for_test();
	REQUIRE(db.find_task(id)->title == "Renamed here");
	CHECK(render(*editor.activity_host()).find("Renamed here\xE2\x80\x9D") != std::string::npos);
}

TEST_CASE("a stale save shows the other person's change in the Activity", "[task_page][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-activity-stale"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto                 editor = make_coach_editor(db, users, id);
	tasks::update_fields theirs;
	theirs.title = "Their title";
	REQUIRE(db.update_task(id, theirs, db.find_task(id)->version, 2).has_value());

	editor.set_title_for_test("Mine");
	editor.save_for_test(); // refused as stale; the page adopts their row
	REQUIRE(db.find_task(id)->title == "Their title");
	CHECK(render(*editor.activity_host()).find("Their title\xE2\x80\x9D") != std::string::npos);
}


TEST_CASE("the side panel's Details toggle opens and closes it", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-details"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	CHECK(tag_with_id(render(editor), "task-details-toggle").find("aria-expanded=\"false\"") != std::string::npos);
	editor.toggle_details_for_test();
	CHECK(tag_with_id(render(editor), "task-details-toggle").find("aria-expanded=\"true\"") != std::string::npos);
}

// ── Fix round 1: the Status select always shows the stored status ─────────

TEST_CASE("after a stale save is adopted, the Status select shows the status someone else moved it to",
          "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"page-status-adopt"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	REQUIRE(editor.status_text_for_test() == "To do");

	REQUIRE(db.move_task(id, tasks::status::review, 0, db.find_task(id)->version, 2).has_value());

	editor.set_title_for_test("Mine");
	editor.save_for_test();
	REQUIRE(editor.has_conflict_detail());
	CHECK(editor.status_text_for_test() == "Review");
}

TEST_CASE("without JavaScript, a Status chosen and then Save changes moves the task and saves the fields",
          "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"page-status-nojs-save"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const auto                  id = db.create_task(minimal_task("Original"), 1);

	auto editor = make_coach_editor(db, users, id);
	editor.choose_status_for_test(tasks::status::review);
	editor.set_title_for_test("Edited");
	editor.save_for_test();

	const auto now = db.find_task(id).value();
	CHECK(now.task_status == tasks::status::review);
	CHECK(now.title == "Edited");
	CHECK(toasts.said() == "Saved, and moved to Review.");
	CHECK(editor.status_text_for_test() == "Review");
}

TEST_CASE("Save changes with a Status chosen but move_cards revoked saves the fields, says the status was not "
          "changed, and resets the select",
          "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"page-status-nojs-revoked"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const auto                  id = db.create_task(minimal_task("Original"), 1);

	const auto         held = auth::capabilities_for(auth::role::student);
	tasks::task_editor editor{db, id,   tasks::permissions_for(held, db.settings()), held, fixed_actor(held),
	                          9,  users};
	REQUIRE(editor.has_status_select());

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	editor.choose_status_for_test(tasks::status::done);
	editor.set_title_for_test("Edited");
	editor.save_for_test();

	const auto now = db.find_task(id).value();
	CHECK(now.task_status == tasks::status::todo);
	CHECK(now.title == "Edited");
	CHECK(toasts.said() == "Saved.");
	CHECK(editor.summary_text().find("The status was not changed") != std::string::npos);
	CHECK(editor.status_text_for_test() == "To do");
}

TEST_CASE("a task save after the sign-in ended writes nothing and touches no widget")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"editor-signed-out"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const auto                  id      = db.create_task(minimal_task("Original"), 1);
	const auto                  history = db.events_for(id).size();

	const auto coach = auth::capabilities_for(auth::role::coach);
	// Built while signed in; by the press, another device has ended the
	// sign-in, so the re-check answers nullopt (and, in the app, has already
	// moved the tab to /members).
	tasks::task_editor editor{db, id,   tasks::permissions_for(coach, db.settings()), coach, signed_out_actor(),
	                          1,  users};

	editor.set_title_for_test("Renamed");
	editor.save_for_test();

	CHECK(db.find_task(id)->title == "Original");
	CHECK(db.events_for(id).size() == history);
	// It returned before reporting anything, success or failure.
	CHECK(toasts.said().empty());
	CHECK(editor.summary_text().empty());
}

TEST_CASE("a task save uses the capabilities the re-check returns, not those it was built with")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-fresh-capabilities"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	// Members may not edit details; the editor was built for a coach, who
	// may, and the coach has since been made a student.
	auto settings                      = db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	const auto         coach = auth::capabilities_for(auth::role::coach);
	tasks::task_editor editor{db,
	                          id,
	                          tasks::permissions_for(coach, db.settings()),
	                          coach,
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          1,
	                          users};

	editor.set_title_for_test("Renamed");
	editor.save_for_test();

	CHECK(db.find_task(id)->title == "Original");
	CHECK(editor.summary_text() == "You are no longer permitted to edit this task's details.");
}

// ── Unsaved work and settling ─────────────────────────────────────────────

namespace
{
	struct settle_fixture
	{
		Wt::Test::WTestEnvironment env;
		Wt::WApplication           app{env};
		temp_db                    file{"editor-settle"};
		tasks::task_db             db{file.path()};
		auth::user_db              users{file.path()};
		long long                  id{db.create_task(minimal_task("Wire the drivetrain"), 1)};
		int                        settled{0};

		std::unique_ptr<tasks::task_editor> make(ui::actor_check check)
		{
			const auto caps = auth::capabilities_for(auth::role::coach);
			auto e = std::make_unique<tasks::task_editor>(db, id, tasks::permissions_for(caps, db.settings()), caps,
			                                              std::move(check), 1, users);
			e->settled().connect([this] { ++settled; });
			return e;
		}
	};
} // namespace

TEST_CASE("a fresh editor has no unsaved work")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	CHECK_FALSE(editor->has_unsaved_work());
}

TEST_CASE("a typed title is unsaved work until it is saved")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	editor->set_title_for_test("New");
	CHECK(editor->has_unsaved_work());
	editor->save_for_test();
	CHECK_FALSE(editor->has_unsaved_work());
	CHECK(f.settled == 1);
}

TEST_CASE("a half-typed comment is unsaved work across a title save")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	editor->set_comment_body_for_test("half a thought");
	editor->set_title_for_test("New");
	editor->save_for_test();
	CHECK(editor->has_unsaved_work());
	CHECK(f.settled == 1);
}

TEST_CASE("a status change alone settles clean")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	editor->set_status_for_test(tasks::status::in_progress);
	CHECK(f.settled == 1);
	CHECK_FALSE(editor->has_unsaved_work());
}

TEST_CASE("settled does not fire when the sign-in has ended")
{
	settle_fixture f;
	auto           editor = f.make(signed_out_actor());
	editor->set_title_for_test("New");
	editor->save_for_test();
	CHECK(f.settled == 0);
}

TEST_CASE("a comment posted through the editor settles the editor exactly once")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	editor->set_comment_body_for_test("looks good");
	editor->post_comment_for_test();
	CHECK(f.settled == 1);
	CHECK_FALSE(editor->has_unsaved_work());
}

TEST_CASE("the feed's settling still reaches the editor once after an archive rebuilt the page")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	editor->press_archive_for_test();
	CHECK(f.settled == 1);
	editor->press_archive_for_test();
	CHECK(f.settled == 2);
	f.settled = 0;
	editor->set_comment_body_for_test("after the rebuilds");
	editor->post_comment_for_test();
	CHECK(f.settled == 1);
}

TEST_CASE("revert settles")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	editor->set_title_for_test("Typed");
	editor->revert_for_test();
	CHECK(f.settled == 1);
	CHECK_FALSE(editor->has_unsaved_work());
}

TEST_CASE("watching and unwatching settle")
{
	settle_fixture f;
	auto           editor = f.make(live_actor());
	editor->press_watch_for_test();
	CHECK(f.settled == 1);
	editor->press_watch_for_test();
	CHECK(f.settled == 2);
}

TEST_CASE("adding and removing a blocker settle")
{
	settle_fixture f;
	const auto     other  = f.db.create_task(minimal_task("Order the stock"), 1);
	auto           editor = f.make(live_actor());
	editor->add_blocker_for_test(0);
	CHECK(f.settled == 1);
	REQUIRE(f.db.blockers_of(f.id).size() == 1);
	editor->remove_blocker_for_test(other);
	CHECK(f.settled == 2);
	CHECK(f.db.blockers_of(f.id).empty());
}

TEST_CASE("a blocker add refused for permission still settles, and a signed-out one does not")
{
	settle_fixture f;
	f.db.create_task(minimal_task("Order the stock"), 1);
	auto settings                      = f.db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(f.db.update_settings(settings, 1) != 0);

	// Rendered for a coach, but the sign-in now holds only a student's rights:
	// the press re-derives them and refuses.
	const auto         coach   = auth::capabilities_for(auth::role::coach);
	const auto         student = auth::capabilities_for(auth::role::student);
	tasks::task_editor member{
	  f.db, f.id, tasks::permissions_for(coach, f.db.settings()), coach, fixed_actor(student), 1, f.users};
	int settled = 0;
	member.settled().connect([&settled] { ++settled; });
	member.add_blocker_for_test(0);
	CHECK(settled == 1);
	CHECK(f.db.blockers_of(f.id).empty());

	auto out  = f.make(signed_out_actor());
	f.settled = 0;
	out->add_blocker_for_test(0);
	CHECK(f.settled == 0);
}

// ── Popup mode (the board's quick look) ───────────────────────────────────

namespace
{
	tasks::task_editor make_popup_editor(tasks::task_db& db, auth::user_db& users, long long id,
	                                     tasks::popup_host hooks = {})
	{
		const auto held = auth::capabilities_for(auth::role::coach);
		return tasks::task_editor{db,
		                          id,
		                          tasks::permissions_for(held, db.settings()),
		                          held,
		                          fixed_actor(held),
		                          1,
		                          users,
		                          {},
		                          {},
		                          {},
		                          nullptr,
		                          tasks::editor_host::popup,
		                          std::move(hooks)};
	}

	// The opening tag of the anchor inside the first element with `style`.
	std::string anchor_inside_class(const std::string& html, const std::string& style)
	{
		const auto at = html.find(style);
		if(at == std::string::npos)
		{
			return {};
		}
		const auto open = html.find("<a ", at);
		if(open == std::string::npos)
		{
			return {};
		}
		return html.substr(open, html.find('>', open) - open + 1);
	}
} // namespace

TEST_CASE("popup mode draws the checklist grips, their help and a drop bridge", "[task_page][popup]")
{
	// checklist.js lifts inside the quick look's open <dialog> (inDialog), so
	// the panel there is drawn as on the task page.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-checklist-grip"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id    = db.create_task(minimal_task("Pit cart"), 1);
	const auto     list  = db.add_checklist(id, "Kit", 1).value();
	const auto     items = db.add_items(list, {"Goggles", "Gloves"}).value();

	auto       editor = make_popup_editor(db, users, id);
	const auto html   = render(editor);
	CHECK(html.find("data-checklist-grip") != std::string::npos);
	CHECK(html.find("checklist-item-" + std::to_string(items[0]) + "-grip") != std::string::npos);
	CHECK(html.find("checklist-grip-help") != std::string::npos);
	CHECK(html.find("checklist-drop-bridge") != std::string::npos);
	CHECK(html.find("checklist-move-stack") != std::string::npos);
}

TEST_CASE("popup mode draws no h1 and no breadcrumb", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-heading"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	auto       editor = make_popup_editor(db, users, id);
	const auto html   = render(editor);
	CHECK(html.find("<h1") == std::string::npos);
	CHECK(html.find("task-breadcrumb") == std::string::npos);
	CHECK(editor.heading_text().empty());
	CHECK(editor.breadcrumb_text().empty());
	// The rest of the header is still there.
	CHECK(editor.meta_text_for_test().find("To do") != std::string::npos);
}

TEST_CASE("popup mode offers Open full page in a new tab", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-full-page"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	auto       editor = make_popup_editor(db, users, id);
	const auto html   = render(editor);
	const auto tag    = tag_with_id(html, "task-open-full-page");
	REQUIRE_FALSE(tag.empty());
	INFO(tag);
	CHECK(tag.find("<a") == 0);
	// The test environment's bookmark URL is relative ("tasks/<id>"); a
	// deployment's is "/tasks/<id>". Either way it names the task's page.
	const auto href_at = tag.find("href=\"");
	REQUIRE(href_at != std::string::npos);
	const auto href = tag.substr(href_at + 6, tag.find('"', href_at + 6) - href_at - 6);
	const auto want = "tasks/" + std::to_string(id);
	CHECK(href.ends_with(want));
	CHECK((href.size() == want.size() || href[href.size() - want.size() - 1] == '/'));
	CHECK(tag.find("target=\"_blank\"") != std::string::npos);
	CHECK(tag.find("wtd=") == std::string::npos);
	CHECK(html.find("Open full page") != std::string::npos);

	// Page mode has no such link: the page IS the full page.
	auto page = make_coach_editor(db, users, id);
	CHECK(tag_with_id(render(page), "task-open-full-page").empty());
}

TEST_CASE("popup mode's blocker links open in a new tab", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-blockers"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id    = db.create_task(minimal_task("Vision pipeline tuning"), 1);
	const auto     other = db.create_task(minimal_task("Wire the hub"), 1);
	REQUIRE(db.add_blocker(id, other, 1).has_value());

	auto       popup     = make_popup_editor(db, users, id);
	const auto popup_tag = anchor_inside_class(render(popup), "task-editor-blocker\"");
	REQUIRE_FALSE(popup_tag.empty());
	CHECK(popup_tag.find("target=\"_blank\"") != std::string::npos);

	auto       page     = make_coach_editor(db, users, id);
	const auto page_tag = anchor_inside_class(render(page), "task-editor-blocker\"");
	REQUIRE_FALSE(page_tag.empty());
	CHECK(page_tag.find("target=\"_blank\"") == std::string::npos);
}

TEST_CASE("popup mode's Activity heading is h3", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-activity"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	auto popup = make_popup_editor(db, users, id);
	CHECK(tag_with_id(render(popup), "task-activity-heading").find("<h3") == 0);
	auto page = make_coach_editor(db, users, id);
	CHECK(tag_with_id(render(page), "task-activity-heading").find("<h2") == 0);
}

TEST_CASE("a title save in popup mode tells the host", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-title"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	std::vector<std::string> titles;
	tasks::popup_host        hooks;
	hooks.title_changed = [&titles](const std::string& t) { titles.push_back(t); };
	auto editor         = make_popup_editor(db, users, id, std::move(hooks));
	editor.set_title_for_test("Renamed");
	editor.save_for_test();
	REQUIRE(titles.size() == 1);
	CHECK(titles.front() == "Renamed");
	CHECK(db.find_task(id)->title == "Renamed");
}

TEST_CASE("a save after a stale refusal tells the host the title it saved", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-title-stale"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	std::vector<std::string> titles;
	tasks::popup_host        hooks;
	hooks.title_changed = [&titles](const std::string& t) { titles.push_back(t); };
	auto editor         = make_popup_editor(db, users, id, std::move(hooks));

	// Someone else renames it while this popup is open.
	tasks::update_fields theirs;
	theirs.title = "Vision tuning";
	REQUIRE(db.update_task(id, theirs, db.find_task(id)->version, /*actor_id=*/2).has_value());

	// This save is refused stale, and the editor adopts their title.
	editor.set_title_for_test("Vision tuning");
	editor.save_for_test();
	REQUIRE(editor.has_conflict_detail());

	// The second save keeps that title: not a rename against what was
	// adopted, but the popup's heading still says the old one.
	editor.save_for_test();
	REQUIRE_FALSE(editor.has_conflict_detail());
	REQUIRE_FALSE(titles.empty());
	CHECK(titles.back() == "Vision tuning");
}

TEST_CASE("archiving in popup mode tells the host and does not rebuild", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-archive"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	int               archived = 0;
	tasks::popup_host hooks;
	hooks.archived = [&archived] { ++archived; };
	auto editor    = make_popup_editor(db, users, id, std::move(hooks));
	int  settled   = 0;
	editor.settled().connect([&settled] { ++settled; });

	editor.open_archive_for_test();
	REQUIRE(editor.archive_dialog_open_for_test());
	editor.press_archive_for_test();
	CHECK(archived == 1);
	CHECK(db.find_task(id)->is_archived);
	CHECK_FALSE(editor.archive_dialog_open_for_test());
	// Not rebuilt: the live task's "Archive this task…" is still what the
	// menu holds, and no settle follows the hand-off to the host.
	CHECK(editor.archive_button_text() == "Archive this task…");
	CHECK(settled == 0);
}

TEST_CASE("popup mode's comment links to the site's own pages open in a new tab", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-comment-link"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id    = db.create_task(minimal_task("Vision pipeline tuning"), 1);
	const auto     other = db.create_task(minimal_task("Wire the hub"), 1);
	const auto     body  = "See [the hub](/tasks/" + std::to_string(other) + ").";

	auto popup = make_popup_editor(db, users, id);
	popup.set_comment_body_for_test(body);
	popup.post_comment_for_test();
	const auto popup_html = render(popup);
	const auto popup_link = popup_html.find("href=\"/tasks/" + std::to_string(other) + "\"");
	REQUIRE(popup_link != std::string::npos);
	CHECK(popup_html.substr(popup_link, popup_html.find('>', popup_link) - popup_link).find("_blank") !=
	      std::string::npos);

	auto       page      = make_coach_editor(db, users, id);
	const auto page_html = render(page);
	const auto page_link = page_html.find("href=\"/tasks/" + std::to_string(other) + "\"");
	REQUIRE(page_link != std::string::npos);
	CHECK(page_html.substr(page_link, page_html.find('>', page_link) - page_link).find("_blank") ==
	      std::string::npos);
}

TEST_CASE("first_control is Title when editable, else the first enabled control", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-first-control"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Vision pipeline tuning"), 1);

	auto        editable = make_popup_editor(db, users, id);
	auto* const title    = editable.first_control();
	REQUIRE(title != nullptr);
	CHECK(title->valueText().toUTF8() == "Vision pipeline tuning");

	// An archived task's fields are disabled: the first control left is
	// one a person can still press.
	const auto loaded = db.find_task(id).value();
	REQUIRE(db.archive_task(id, loaded.version, 1).has_value());
	auto        frozen = make_popup_editor(db, users, id);
	auto* const first  = frozen.first_control();
	REQUIRE(first != nullptr);
	CHECK(first->isEnabled());
	CHECK(first->valueText().toUTF8() != "Vision pipeline tuning");
}

// ── A review task moves only with its draft ────────────────────────────────

TEST_CASE("a review task's save, status and archive are refused: it moves with its draft", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"page-review-locked"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const auto made = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(made.has_value());

	auto editor = make_coach_editor(db, users, made->id);

	editor.set_title_for_test("Edited");
	editor.save_for_test();
	CHECK(db.find_task(made->id)->title == "Review: Draft of the FRC page");
	CHECK(editor.summary_text() == "This review moves with its draft.");

	editor.set_status_for_test(tasks::status::done);
	CHECK(db.find_task(made->id)->task_status == tasks::status::review);
	CHECK(editor.summary_text() == "This review moves with its draft.");

	editor.press_archive_for_test();
	CHECK_FALSE(db.find_task(made->id)->is_archived);
	CHECK(editor.summary_text() == "This review moves with its draft.");
}

TEST_CASE("a review task's page offers nothing its draft moves, and says why", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"page-review-offers"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const auto made = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page",
	                                   "[See what this draft changes](/admin/pages/frc/changes/submission/1)\n\n"
	                                   "Only coaches and site drafters can open the changes.",
	                                   2, {2});
	REQUIRE(made.has_value());

	auto       editor = make_coach_editor(db, users, made->id);
	const auto html   = render(editor);
	INFO(html);
	// Status reads, beside it the reason; no select, no Save, no Archive.
	CHECK_FALSE(editor.has_status_select());
	CHECK(editor.status_text_for_test() == "Review");
	CHECK(html.find("id=\"task-review-locked\"") != std::string::npos);
	CHECK(html.find("This review moves with its draft.") != std::string::npos);
	CHECK_FALSE(editor.title_enabled_for_test());
	CHECK_FALSE(editor.has_save_control());
	CHECK_FALSE(editor.has_archive_control());
	CHECK(html.find("You do not have permission to edit this task's details.") == std::string::npos);
	// The description is drawn as it reads: its link and the access note.
	CHECK(html.find("task-description-preview") != std::string::npos);
	CHECK(html.find("href=\"/admin/pages/frc/changes/submission/1\"") != std::string::npos);
	CHECK(html.find("Only coaches and site drafters can open the changes.") != std::string::npos);
	// The comment box says the board is team-wide, and the box is described
	// by it.
	const auto note = tag_with_id(html, "comment-review-note");
	REQUIRE_FALSE(note.empty());
	CHECK(html.find("The task board is seen by the whole team. Keep students' names and photo descriptions out of "
	                "comments.") != std::string::npos);
	CHECK(tag_with_id(html, "comment-body").find("comment-review-note") != std::string::npos);
}

TEST_CASE("an ordinary task's comment box has no review note", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"page-no-review-note"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const auto                 id = db.create_task(minimal_task("Mount the chassis"), 1);

	auto       editor = make_coach_editor(db, users, id);
	const auto html   = render(editor);
	CHECK(html.find("comment-review-note") == std::string::npos);
	CHECK(html.find("task-review-locked") == std::string::npos);
	CHECK(editor.has_archive_control());
}

TEST_CASE("a comment prefilled by the page is in the box and focused", "[task_page]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"page-comment-prefill"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const auto made = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(made.has_value());

	auto editor = make_coach_editor(db, users, made->id);
	CHECK(editor.comment_body_for_test().empty());
	editor.prefill_comment("> Photo 6 of 12, replaced\n\n[See this change](https://example.org/x#change-a)");
	CHECK(editor.comment_body_for_test() ==
	      "> Photo 6 of 12, replaced\n\n[See this change](https://example.org/x#change-a)");
	CHECK(app.focus() == "comment-body");
}

// ── The server's mark: one owner for the chips and the pending items ─────

namespace
{
	// Everything the editor has queued for the browser, in order: a widget
	// never rendered sends its doJavaScript() with its first render.
	std::string queued_js(Wt::WWidget& widget)
	{
		std::stringstream html;
		Wt::WStringStream js;
		widget.htmlText(html, js);
		return js.str();
	}

	constexpr std::string_view popup_marked   = "ntrDialog.dirtyFrom('save-task')";
	constexpr std::string_view popup_unmarked = "ntrDialog.undirtyFrom('save-task')";

	// Whether the quick look's last word on its popup was "holds work".
	bool popup_left_marked(const std::string& js)
	{
		const auto marked   = js.rfind(popup_marked);
		const auto unmarked = js.rfind(popup_unmarked);
		return marked != std::string::npos && (unmarked == std::string::npos || marked > unmarked);
	}

	tasks::checklist_panel& checklists_of(tasks::task_editor& editor)
	{
		auto* const found = find_by_id<tasks::checklist_panel>(editor, "task-checklists");
		REQUIRE(found != nullptr);
		return *found;
	}
} // namespace

TEST_CASE("a chip added then removed leaves no mark on the quick look", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"popup-chip-undone"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     member = users.create_user("riley", "Riley Chen", auth::role::student, auth::actor::system());
	REQUIRE(member.has_value());
	const auto id = db.create_task(minimal_task("Wire the drivetrain"), 1);

	auto editor = make_popup_editor(db, users, id);
	editor.set_assignee_checked_for_test(member->user_id, true);
	CHECK(editor.server_mark_due_for_test());
	editor.set_assignee_checked_for_test(member->user_id, false);
	CHECK_FALSE(editor.server_mark_due_for_test());
	CHECK_FALSE(editor.has_unsaved_work());

	const auto js = queued_js(editor);
	INFO(js);
	CHECK(js.find(popup_marked) != std::string::npos);
	CHECK(js.find(popup_unmarked) != std::string::npos);
	CHECK_FALSE(popup_left_marked(js));
}

TEST_CASE("a chip removed keeps the quick look's mark while checklist items are pending", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"popup-chip-with-pending"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     member = users.create_user("riley", "Riley Chen", auth::role::student, auth::actor::system());
	REQUIRE(member.has_value());
	const auto id   = db.create_task(minimal_task("Pit cart"), 1);
	const auto list = db.add_checklist(id, "Kit", 1).value();

	auto  editor = make_popup_editor(db, users, id);
	auto& panel  = checklists_of(editor);
	panel.type_new_item_for_test(list, "Tape");
	panel.add_item_for_test(list);
	REQUIRE(panel.pending_count() == 1);

	editor.set_assignee_checked_for_test(member->user_id, true);
	editor.set_assignee_checked_for_test(member->user_id, false);
	CHECK(editor.server_mark_due_for_test());
	CHECK(popup_left_marked(queued_js(editor)));

	// The item removed too: nothing is left for the mark to stand for.
	panel.remove_pending_for_test(1);
	REQUIRE(panel.pending_count() == 0);
	CHECK_FALSE(editor.server_mark_due_for_test());
	CHECK_FALSE(popup_left_marked(queued_js(editor)));
}

TEST_CASE("pending items removed keep the mark while a chip is still added", "[task_page][popup]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"popup-pending-with-chip"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     member = users.create_user("riley", "Riley Chen", auth::role::student, auth::actor::system());
	REQUIRE(member.has_value());
	const auto id   = db.create_task(minimal_task("Pit cart"), 1);
	const auto list = db.add_checklist(id, "Kit", 1).value();

	auto  editor = make_popup_editor(db, users, id);
	auto& panel  = checklists_of(editor);
	editor.set_assignee_checked_for_test(member->user_id, true);
	panel.type_new_item_for_test(list, "Tape");
	panel.add_item_for_test(list);
	panel.remove_pending_for_test(1);
	CHECK(editor.server_mark_due_for_test());
	CHECK(popup_left_marked(queued_js(editor)));
}

TEST_CASE("Revert in the quick look leaves its popup unmarked, pending items and a chip both undone",
          "[task_page][popup]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"popup-revert-unmarks"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     member = users.create_user("riley", "Riley Chen", auth::role::student, auth::actor::system());
	REQUIRE(member.has_value());
	const auto id   = db.create_task(minimal_task("Pit cart"), 1);
	const auto list = db.add_checklist(id, "Kit", 1).value();

	auto  editor = make_popup_editor(db, users, id);
	auto& panel  = checklists_of(editor);
	panel.type_new_item_for_test(list, "Tape");
	panel.add_item_for_test(list);
	editor.set_assignee_checked_for_test(member->user_id, true);
	REQUIRE(editor.server_mark_due_for_test());

	editor.revert_for_test();
	CHECK(panel.pending_count() == 0);
	CHECK_FALSE(editor.assignee_checked_for_test(member->user_id));
	CHECK_FALSE(editor.server_mark_due_for_test());
	CHECK_FALSE(editor.has_unsaved_work());
	CHECK_FALSE(popup_left_marked(queued_js(editor)));
}
