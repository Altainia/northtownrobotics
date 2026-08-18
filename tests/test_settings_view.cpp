#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "auth/role.hpp"
#include "tasks/settings_view.hpp"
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

TEST_CASE("every toggle renders, checked to match stored state")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-render"};
	tasks::task_db db{file.path()};

	auto stored                      = db.settings();
	stored.allow_member_move_columns = false;
	REQUIRE(db.update_settings(stored, 1) == 1);

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), /*actor_id=*/1};

	CHECK_FALSE(view.toggle_checked("allow_member_move_columns"));
	CHECK(view.toggle_checked("allow_abandon"));
}

TEST_CASE("saving a toggle persists it and records one audit row")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-save"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 4};

	view.set_toggle_for_test("allow_abandon", false);
	view.save_for_test();

	CHECK_FALSE(db.settings().allow_abandon);

	const auto events = db.settings_events();
	REQUIRE(events.size() == 1);
	CHECK(events.front().field_name == "allow_abandon");
	CHECK(events.front().actor_id == 4);
}

TEST_CASE("a task type can be added and shows in the list")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-type"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 1};
	view.add_type_for_test("Programming", "#00539b");

	CHECK(db.list_types().size() == 1);
	CHECK(render(view).find("Programming") != std::string::npos);
}

TEST_CASE("the audit log renders newest changes")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-audit"};
	tasks::task_db db{file.path()};

	auto next            = db.settings();
	next.allow_abandon   = false;
	REQUIRE(db.update_settings(next, 2) == 1);

	tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 1};
	CHECK(render(view).find("allow_abandon") != std::string::npos);
}
