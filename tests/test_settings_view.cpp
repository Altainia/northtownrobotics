#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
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

// Review round 1 found that omitting auth/user_db.cpp from this binary's
// CMake stanza left the actor-lookup callback's REAL branch unreachable —
// every id in the suite resolved through the default empty callback, so the
// "a removed member" fallback was pinned but the live lookup itself, and the
// dangling-`ctx`-reference bug the wiring in tasks_shell.cpp originally had,
// were both invisible. ONE database file for both connections, exactly as
// test_task_people.cpp's "removing an account purges its assignments
// through the hook" case does — a real auth::user_db and a real
// tasks::task_db, so the lookup this test wires up is the same shape
// tasks_shell.cpp wires in production, not a stand-in.
TEST_CASE("a settings change under a real account renders its display name, "
          "and 'a removed member' once the account is gone")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-actor-lookup"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	// Removal is always someone else's act (auth::admin_error::self_removal),
	// so a second account performs the removal below.
	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto member = users.create_user("rchen", "Riley Chen", auth::role::student, admin->user_id);
	REQUIRE(member.has_value());

	auto next          = db.settings();
	next.allow_abandon = false;
	REQUIRE(db.update_settings(next, member->user_id) == 1);

	const tasks::settings_view::actor_lookup lookup = [&users](long long actor_id) -> std::optional<std::string> {
		const auto found = users.find_user_by_id(actor_id);
		return found.has_value() ? std::optional<std::string>{found->display_name} : std::nullopt;
	};

	{
		tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 1, lookup};
		CHECK(render(view).find("Riley Chen") != std::string::npos);
	}

	REQUIRE(users.remove_user(member->user_id, admin->user_id) == auth::admin_error::none);

	{
		tasks::settings_view view{db, auth::capabilities_for(auth::role::coach), 1, lookup};
		const auto            html = render(view);
		CHECK(html.find("a removed member") != std::string::npos);
		CHECK(html.find("Riley Chen") == std::string::npos);
	}
}
