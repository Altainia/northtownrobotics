#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/terminals_view.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/team_clock.hpp"
#include "auth/role.hpp"
#include "widgets/modal_dialog.hpp"
#include "toast_capture.hpp"

// /attendance/terminals (admin/terminals_view.cpp): register a terminal and
// see its key once, revoke one behind a confirmation, and every press
// refused once the viewer is no longer an admin.
namespace
{
	struct terminals_fixture
	{
		editor_fixture            fixture{"terminals-view"};
		attendance::attendance_db store{fixture.db_path.string()};
		long long                 root_id{0};
		long long                 viewer_id{0};

		terminals_fixture()
		{
			attendance::set_team_zone_name("America/Chicago");
			root_id = fixture.users.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			viewer_id =
			  fixture.users.create_user("avery", "Avery Admin", auth::role::admin, auth::actor::user(root_id))->user_id;
			fixture.session.logged_in    = true;
			fixture.session.user_id      = viewer_id;
			fixture.session.display_name = "Avery Admin";
			fixture.session.user_role    = auth::role::admin;
			fixture.session.capabilities = auth::capabilities_for(auth::role::admin);
			// A signed-in session has a sign-in behind it; refresh_session checks.
			(void)fixture.users.create_session_token(fixture.session);
		}

		std::unique_ptr<Wt::WWidget> open()
		{
			auto ctx       = fixture.context();
			ctx.attendance = &store;
			auto widget    = admin::make_terminals_view(ctx);
			REQUIRE(widget != nullptr);
			return widget;
		}
	};
} // namespace

TEST_CASE("an admin registers a terminal in a popup, and its key is shown there once and works",
          "[terminals_view]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	auto                        widget = f.open();

	CHECK(render(*widget).find("No terminal has been registered yet.") != std::string::npos);
	// With JavaScript the page has a button, not the form.
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "terminal-dialog");
	REQUIRE(dialog != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "terminal-name") == nullptr);
	CHECK_FALSE(dialog->is_open());
	click(*widget, "terminal-register-open");
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Register a terminal");
	REQUIRE(find_by_id<Wt::WWidget>(*dialog, "terminal-name") != nullptr);
	// Cancel first, Register last.
	auto* const cancel = find_by_id<Wt::WPushButton>(*dialog, "terminal-cancel");
	auto* const submit = find_by_id<Wt::WPushButton>(*dialog, "terminal-register");
	REQUIRE(cancel != nullptr);
	REQUIRE(submit != nullptr);
	CHECK(render(*dialog).find("terminal-cancel") < render(*dialog).find("id=\"terminal-register\""));

	type_into(*dialog, "terminal-name", "  Front door ");
	click(*dialog, "terminal-register");

	// The key, in the popup and nowhere else.
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "The key for Front door");
	const auto key = text_of(*dialog, "terminal-key");
	REQUIRE(key.size() == 43);
	const auto terminal = f.store.terminal_for_key(key);
	REQUIRE(terminal.has_value());
	CHECK(terminal->name == "Front door");
	auto* const copy = find_by_id<Wt::WPushButton>(*dialog, "terminal-key-copy");
	REQUIRE(copy != nullptr);
	CHECK(copy->attributeValue("data-copy-text").toUTF8() == key);
	CHECK(find_by_id<Wt::WPushButton>(*dialog, "terminal-key-done") != nullptr);
	CHECK(test_support::toast_said().find("Registered Front door.") != std::string::npos);
	// The new row is in the table behind it at once.
	auto* const table = find_by_id<Wt::WWidget>(*widget, "terminals-table");
	REQUIRE(table != nullptr);
	CHECK(render(*table).find("Front door") != std::string::npos);
	CHECK(find_by_id<Wt::WWidget>(*table, "terminal-key") == nullptr);

	// Closed however it is (the browser's report of Done, Escape, Close),
	// nothing holds the key.
	dialog->browser_closed().emit(dialog->open_serial());
	CHECK_FALSE(dialog->is_open());
	CHECK(find_by_id<Wt::WWidget>(*widget, "terminal-key") == nullptr);
	CHECK(render(*widget).find(key) == std::string::npos);
	CHECK(render(*f.open()).find(key) == std::string::npos);

	// Opened again, it asks for a name, empty.
	click(*widget, "terminal-register-open");
	CHECK(dialog->title() == "Register a terminal");
	REQUIRE(find_by_id<Wt::WLineEdit>(*dialog, "terminal-name") != nullptr);
	CHECK(find_by_id<Wt::WLineEdit>(*dialog, "terminal-name")->valueText().empty());
	CHECK(find_by_id<Wt::WWidget>(*widget, "terminal-key") == nullptr);
}

TEST_CASE("without JavaScript a terminal is registered in the page, and its key is shown once", "[terminals_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	auto                        widget = f.open();

	CHECK(find_by_id<Wt::WWidget>(*widget, "terminal-register-open") == nullptr);
	type_into(*widget, "terminal-name", "  Front door ");
	click(*widget, "terminal-register");

	const auto key = text_of(*widget, "terminal-key");
	REQUIRE(key.size() == 43);
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "terminal-key-panel") != nullptr);
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "terminal-dialog")->is_open());
	const auto terminal = f.store.terminal_for_key(key);
	REQUIRE(terminal.has_value());
	CHECK(terminal->name == "Front door");
	CHECK(test_support::toast_said().find("Registered Front door.") != std::string::npos);

	// The next press that redraws the screen does not draw the key again,
	// and neither does opening the screen afresh.
	click(*widget, "terminal-revoke-" + std::to_string(terminal->id));
	click(*widget, "terminal-revoke-action");
	CHECK(text_of(*widget, "terminal-key").empty());
	CHECK(find_by_id<Wt::WWidget>(*widget, "terminal-key-panel") == nullptr);
	CHECK(render(*f.open()).find(key) == std::string::npos);
}

TEST_CASE("a terminal with no name is refused in the popup, the typing kept, and nothing is registered",
          "[terminals_view]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	auto                        widget = f.open();

	click(*widget, "terminal-register-open");
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "terminal-dialog");
	type_into(*dialog, "terminal-name", "   ");
	click(*dialog, "terminal-register");
	CHECK(dialog->is_open());
	CHECK(text_of(*dialog, "terminal-name-error").find("Give the terminal a name") != std::string::npos);
	CHECK(text_of(*dialog, "terminal-dialog-summary").find("it needs a name") != std::string::npos);
	CHECK(find_by_id<Wt::WLineEdit>(*dialog, "terminal-name")->valueText().toUTF8() == "   ");
	CHECK(f.store.terminals().empty());
}

TEST_CASE("without JavaScript a terminal with no name is refused and nothing is registered", "[terminals_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	auto                        widget = f.open();

	type_into(*widget, "terminal-name", "   ");
	click(*widget, "terminal-register");
	CHECK(text_of(*widget, "terminal-name-error").find("Give the terminal a name") != std::string::npos);
	CHECK(f.store.terminals().empty());
}

TEST_CASE("revoke asks first in the screen's popup, then stops the key", "[terminals_view]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	const auto                  registered = f.store.register_terminal("Front door");
	auto                        widget     = f.open();

	click(*widget, "terminal-revoke-" + std::to_string(registered.id));
	// Asked, not done, and asked in the popup rather than in the row.
	CHECK(f.store.terminal_for_key(registered.plaintext_key).has_value());
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "terminal-confirm");
	REQUIRE(dialog != nullptr);
	CHECK(dialog->is_open());
	CHECK(dialog->title() == "Revoke Front door?");
	CHECK(render(*dialog).find("Its key stops working at once, and the terminal is turned away until it is "
	                           "registered again with a new key.") != std::string::npos);
	auto* const table = find_by_id<Wt::WWidget>(*widget, "terminals-table");
	REQUIRE(table != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*table, "terminal-revoke-action") == nullptr);
	auto* const safe = find_by_id<Wt::WPushButton>(*widget, "terminal-revoke-safe");
	REQUIRE(safe != nullptr);
	CHECK(safe->text().toUTF8() == "Cancel");
	auto* const action = find_by_id<Wt::WPushButton>(*widget, "terminal-revoke-action");
	REQUIRE(action != nullptr);
	CHECK(action->text().toUTF8() == "Revoke Front door now");
	CHECK(action->hasStyleClass("button-destructive"));

	// Cancel leaves it working.
	click(*widget, "terminal-revoke-safe");
	CHECK_FALSE(dialog->is_open());
	CHECK(f.store.terminal_for_key(registered.plaintext_key).has_value());

	click(*widget, "terminal-revoke-" + std::to_string(registered.id));
	click(*widget, "terminal-revoke-action");
	CHECK_FALSE(dialog->is_open());
	CHECK_FALSE(f.store.terminal_for_key(registered.plaintext_key).has_value());
	CHECK(test_support::toast_said().find("Revoked Front door. Its key no longer works.") != std::string::npos);
	// A revoked terminal has no Revoke button.
	CHECK(find_by_id<Wt::WPushButton>(*widget, "terminal-revoke-" + std::to_string(registered.id)) == nullptr);
}

TEST_CASE("without JavaScript revoke asks in the terminal's row, with the same ids", "[terminals_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	const auto                  registered = f.store.register_terminal("Front door");
	auto                        widget     = f.open();

	click(*widget, "terminal-revoke-" + std::to_string(registered.id));
	CHECK(f.store.terminal_for_key(registered.plaintext_key).has_value());
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "terminal-confirm")->is_open());
	auto* const table = find_by_id<Wt::WWidget>(*widget, "terminals-table");
	REQUIRE(table != nullptr);
	CHECK(text_of(*table, "terminal-revoke-question") == "Revoke Front door?");
	REQUIRE(find_by_id<Wt::WPushButton>(*table, "terminal-revoke-action") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*table, "terminal-revoke-" + std::to_string(registered.id)) == nullptr);

	click(*widget, "terminal-revoke-safe");
	CHECK(find_by_id<Wt::WPushButton>(*widget, "terminal-revoke-" + std::to_string(registered.id)) != nullptr);
	CHECK(f.store.terminal_for_key(registered.plaintext_key).has_value());

	click(*widget, "terminal-revoke-" + std::to_string(registered.id));
	click(*widget, "terminal-revoke-action");
	CHECK_FALSE(f.store.terminal_for_key(registered.plaintext_key).has_value());
	CHECK(test_support::toast_said().find("Revoked Front door. Its key no longer works.") != std::string::npos);
}

TEST_CASE("an admin demoted while the screen is open is refused at the press", "[terminals_view]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	const auto                  registered = f.store.register_terminal("Front door");
	auto                        widget     = f.open();

	// Revoke pressed while still an admin; then another admin demotes them
	// to coach before they confirm.
	click(*widget, "terminal-revoke-" + std::to_string(registered.id));
	REQUIRE(f.fixture.users.change_role(f.viewer_id, auth::role::coach, auth::actor::user(f.root_id)) ==
	        auth::admin_error::none);
	click(*widget, "terminal-revoke-action");
	CHECK(f.store.terminal_for_key(registered.plaintext_key).has_value());
	CHECK(render(*widget).find("you are no longer permitted to manage attendance terminals") != std::string::npos);

	// Nor can they register one.
	click(*widget, "terminal-register-open");
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "terminal-dialog");
	type_into(*dialog, "terminal-name", "Back door");
	click(*dialog, "terminal-register");
	CHECK(f.store.terminals().size() == 1);
	CHECK_FALSE(dialog->is_open());
}

TEST_CASE("refused entries are listed with a sentence for each reason", "[terminals_view]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	terminals_fixture           f;
	const auto                  registered = f.store.register_terminal("Front door");
	const auto now = std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now());
	f.store.record(registered.id, "3f2b8c4e-1d7a-4b5e-9c3f-000000000001", "005555", now, now,
	               *attendance::team_zone());
	f.store.record(registered.id, "3f2b8c4e-1d7a-4b5e-9c3f-000000000002", "005555",
	               attendance::sys_seconds{std::chrono::seconds{7}}, now, *attendance::team_zone());

	const auto html = render(*f.open());
	CHECK(html.find("Refused entries, newest first") != std::string::npos);
	CHECK(html.find("Nobody held this number at that time.") != std::string::npos);
	CHECK(html.find("Typed before the terminal was registered") != std::string::npos);
	// Shown in Chicago (31 December 1969), in the reader's order and clock.
	CHECK(html.find("January 1, 1970") == std::string::npos);
	CHECK(html.find("December 31, 1969, 6:00 pm") != std::string::npos);
}
