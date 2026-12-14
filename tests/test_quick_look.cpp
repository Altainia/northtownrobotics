#include <Wt/Core/observing_ptr.hpp>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/quick_look.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/modal_dialog.hpp"
#include "actor_check_fixture.hpp"
#include "tasks_test_fixture.hpp"
#include "toast_capture.hpp"

namespace
{
	// A bare host: a container holding the popup and one anchor standing in
	// for a task's name on the host's page, and a record of every hook call.
	struct bare_host
	{
		explicit bare_host(tasks::task_db& db, auth::user_db& users, ui::actor_check check,
		                   std::string where = "timeline"):
		  where_text{std::move(where)}
		{
			dialog = root.addNew<ui::modal_dialog>("timeline-dialog", "Task");
			anchor = root.addNew<Wt::WAnchor>();
			anchor->setId("task-name");
			fallback = root.addNew<Wt::WAnchor>();
			fallback->setId("today-link");
			look = std::make_unique<tasks::quick_look>(
			  *dialog,
			  tasks::quick_look_deps{.db        = db,
			                         .users     = users,
			                         .check     = std::move(check),
			                         .viewer_id = 1,
			                         .media_dir = {},
			                         .site_url  = {},
			                         .formats   = {},
			                         .zone      = nullptr,
			                         .on_viewed = [this] { ++viewed; }},
			  tasks::quick_look_host{
			    .where          = where_text,
			    .redraw         = [this] { ++redraws; },
			    .link_for       = [this](long long) -> Wt::WWidget* { return link_shown ? anchor : nullptr; },
			    .fallback_focus = [this]() -> const Wt::WWidget& { return *fallback; },
			    .announce       = [this](const std::string& words) { announced.push_back(words); },
			    .alert          = [this](const std::string& words) { alerted.push_back(words); },
			    .held           = [this](const auth::capability_set&) { ++held_calls; },
			  });
		}

		void browser_close() { dialog->browser_closed().emit(dialog->open_serial()); }

		std::string                        where_text;
		Wt::WContainerWidget               root;
		ui::modal_dialog*                  dialog{nullptr};
		Wt::WAnchor*                       anchor{nullptr};
		Wt::WAnchor*                       fallback{nullptr};
		std::unique_ptr<tasks::quick_look> look;
		bool                               link_shown{true};
		int                                viewed{0};
		int                                redraws{0};
		int                                held_calls{0};
		std::vector<std::string>           announced;
		std::vector<std::string>           alerted;
	};

	ui::actor_check coach()
	{
		return fixed_actor(auth::capabilities_for(auth::role::coach));
	}
} // namespace

TEST_CASE("opening marks the task viewed and calls on_viewed")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-viewed"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 2);
	db.set_watching(1, id, true);
	tasks::update_fields edit;
	edit.title = "Fix the intake, again";
	REQUIRE(db.update_task(id, edit, db.find_task(id)->version, 2).has_value());
	REQUIRE(db.unread_count(1) > 0);

	bare_host host{db, users, coach()};
	host.look->open(id);
	CHECK(db.unread_count(1) == 0);
	CHECK(host.viewed == 1);
	CHECK(host.dialog->is_open());
	CHECK(host.dialog->title() == "Fix the intake, again");
	CHECK(host.look->title() == "Fix the intake, again");
	CHECK(host.look->editor() != nullptr);
	CHECK(host.dialog->hasStyleClass("modal-dialog-wide"));
	CHECK(host.held_calls == 1);
}

TEST_CASE("an archived task does not open, redraws and announces that it is gone")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-archived"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);
	REQUIRE(db.archive_task(id, db.find_task(id)->version, 2).has_value());

	bare_host host{db, users, coach()};
	host.look->open(id);
	CHECK_FALSE(host.dialog->is_open());
	CHECK(host.look->editor() == nullptr);
	CHECK(host.redraws == 1);
	CHECK(host.viewed == 0);
	// Said in place, not as a toast: the reader asked for a task that is gone.
	CHECK(host.announced.empty());
	REQUIRE(host.alerted.size() == 1);
	CHECK(host.alerted.front() == "Fix the intake is no longer on the timeline.");
}

TEST_CASE("closing redraws and returns focus to the task's link, or the fallback when it has none")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-close"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};

	SECTION("the link is still shown")
	{
		host.look->open(id);
		host.browser_close();
		CHECK_FALSE(host.dialog->is_open());
		CHECK(host.redraws == 1);
		CHECK(host.look->focus_returned_to_for_test() == "task-name");
	}
	SECTION("the link is gone")
	{
		host.link_shown = false;
		host.look->open(id);
		host.browser_close();
		CHECK(host.redraws == 1);
		CHECK(host.look->focus_returned_to_for_test() == "today-link");
	}
	CHECK(host.look->editor() == nullptr);
	CHECK(host.announced.empty());
}

TEST_CASE("archiving from inside announces it and retires the editor until the next open")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-archive"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id    = db.create_task(minimal_task("Fix the intake"), 1);
	const auto     other = db.create_task(minimal_task("Wire the arm"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	Wt::Core::observing_ptr<tasks::task_editor> watched{host.look->editor()};
	REQUIRE(watched);
	watched->press_archive_for_test();

	CHECK(db.find_task(id)->is_archived);
	CHECK_FALSE(host.dialog->is_open());
	CHECK(host.look->editor() == nullptr);
	REQUIRE(host.announced.size() == 1);
	CHECK(host.announced.front() == "Fix the intake was archived.");
	CHECK(host.look->focus_returned_to_for_test() == "today-link");
	// Retired, not destroyed: out of the dialog, still alive.
	CHECK(watched);
	CHECK(host.dialog->content()->count() == 0);

	host.look->open(other);
	CHECK_FALSE(watched);
	CHECK(host.look->title() == "Wire the arm");
}

TEST_CASE("a signed-out check opens nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-signed-out"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, signed_out_actor()};
	host.look->open(id);
	CHECK_FALSE(host.dialog->is_open());
	CHECK(host.look->editor() == nullptr);
	CHECK(host.redraws == 0);
	CHECK(host.viewed == 0);
	CHECK(host.held_calls == 0);
	CHECK(host.announced.empty());
}
