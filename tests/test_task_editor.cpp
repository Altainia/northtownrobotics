#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "auth/role.hpp"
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
	auto           fields = minimal_task("Mount the chassis");
	fields.description    = "Use the 4-40 screws.";
	const auto id         = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	CHECK(editor.title_value() == "Mount the chassis");
	CHECK(editor.description_value() == "Use the 4-40 screws.");
}

TEST_CASE("a description renders as markdown, with links intact")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-markdown"};
	tasks::task_db db{file.path()};
	auto           fields = minimal_task("Replicate this part");
	fields.description    = "See [the model](https://grabcad.com/model).";
	const auto id         = db.create_task(fields, 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	const auto html = render(editor);
	CHECK(html.find("https://grabcad.com/model") != std::string::npos);
}

TEST_CASE("a stale save is refused, keeps what was typed, and names the conflict")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-conflict"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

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
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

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
	const auto     id = db.create_task(minimal_task("Original"), 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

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
	const auto     id = db.create_task(minimal_task("Tracked"), 1);

	const auto loaded = db.find_task(id).value();
	tasks::update_fields edit;
	edit.title = "Renamed";
	REQUIRE(db.update_task(id, edit, loaded.version, 1).has_value());

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach), 1};

	const auto html = render(editor);
	CHECK(html.find("Tracked") != std::string::npos);
	CHECK(html.find("Renamed") != std::string::npos);
}

TEST_CASE("a member who may not edit details gets a read-only view")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"editor-readonly"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Locked"), 1);

	auto settings                   = db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	tasks::task_editor editor{db, id,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student), 9};

	CHECK_FALSE(editor.has_save_control());
}
