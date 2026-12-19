#include <Wt/Core/observing_ptr.hpp>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/checklist_panel.hpp"
#include "tasks/copy_task_form.hpp"
#include "tasks/quick_look.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/confirm_popup.hpp"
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
			dialog  = root.addNew<ui::modal_dialog>("timeline-dialog", "Task");
			confirm = root.addNew<ui::confirm_popup>("timeline-confirm");
			anchor  = root.addNew<Wt::WAnchor>();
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
			                         .on_viewed = [this] { ++viewed; },
			                         .confirm   = confirm},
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
		ui::confirm_popup*                 confirm{nullptr};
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

	// Another person's edit of the task's description: it moves the task's
	// version and nothing on the board.
	void edit_elsewhere(tasks::task_db& db, long long id, const std::string& description)
	{
		const auto           now = db.find_task(id);
		tasks::update_fields edit;
		edit.title        = now->title;
		edit.description  = description;
		edit.type_id      = now->type_id;
		edit.start_date   = now->start_date;
		edit.end_date     = now->end_date;
		edit.assignee_ids = now->assignee_ids;
		REQUIRE(db.update_task(id, edit, now->version, 2).has_value());
	}

	std::string text_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const text = dynamic_cast<Wt::WText*>(root.findById(id));
		return text == nullptr ? std::string{"<absent>"} : text->text().toUTF8();
	}

	Wt::WPushButton* button_in(Wt::WWidget& root, const std::string& id)
	{
		return dynamic_cast<Wt::WPushButton*>(root.findById(id));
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

TEST_CASE("live: a task changed elsewhere gets the note once, and the typing is left alone", "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-changed"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);

	// Nothing changed: no note.
	host.look->live_check();
	CHECK(text_of(host.root, "quick-look-changed").empty());
	CHECK(button_in(host.root, "quick-look-reload") == nullptr);

	editor->set_title_for_test("Fix the intake, half typed");
	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();

	CHECK(text_of(host.root, "quick-look-changed") ==
	      "This task was changed since you opened it. Reload it to see the change.");
	auto* const reload = button_in(host.root, "quick-look-reload");
	REQUIRE(reload != nullptr);
	CHECK(reload->text().toUTF8() == "Reload");
	// The editor is the same one, holding what was typed.
	CHECK(host.look->editor() == editor);
	CHECK(editor->title_value() == "Fix the intake, half typed");
	CHECK(editor->has_unsaved_work());
	CHECK(host.dialog->is_open());
	CHECK(host.redraws == 0);

	// Once: another change and another tick draw nothing more.
	edit_elsewhere(db, id, "Use the newer roller.");
	host.look->live_check();
	host.look->live_check();
	CHECK(host.look->notes_drawn_for_test() == 1);
	CHECK(editor->title_value() == "Fix the intake, half typed");
}

TEST_CASE("live: the editor's own save is no change", "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-own"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);
	editor->set_title_for_test("Fix the intake now");
	editor->save_for_test();
	REQUIRE(db.find_task(id)->title == "Fix the intake now");

	host.look->live_check();
	CHECK(text_of(host.root, "quick-look-changed").empty());
	CHECK(button_in(host.root, "quick-look-reload") == nullptr);
	CHECK(host.look->notes_drawn_for_test() == 0);
}

TEST_CASE("live: a task archived elsewhere says so and offers Close", "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-archived"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);
	editor->set_title_for_test("Typed before the archive");

	SECTION("straight from the open") {}
	SECTION("after the changed note")
	{
		edit_elsewhere(db, id, "First a change.");
		host.look->live_check();
		REQUIRE(button_in(host.root, "quick-look-reload") != nullptr);
	}

	REQUIRE(db.archive_task(id, db.find_task(id)->version, 2).has_value());
	host.look->live_check();

	CHECK(text_of(host.root, "quick-look-archived") == "This task was archived since you opened it.");
	CHECK(text_of(host.root, "quick-look-changed").empty());
	CHECK(button_in(host.root, "quick-look-reload") == nullptr);
	auto* const close = button_in(host.root, "quick-look-archived-close");
	REQUIRE(close != nullptr);
	CHECK(close->text().toUTF8() == "Close");
	// A close request: dialog.js asks first when something is typed.
	CHECK(close->attributeValue("data-dialog-action").toUTF8() == "request-close");
	CHECK(host.look->editor() == editor);
	CHECK(editor->title_value() == "Typed before the archive");

	// Once.
	const auto drawn = host.look->notes_drawn_for_test();
	host.look->live_check();
	CHECK(host.look->notes_drawn_for_test() == drawn);

	// The page no longer shows it once redrawn.
	host.link_shown = false;
	host.browser_close();
	CHECK_FALSE(host.dialog->is_open());
	CHECK(host.redraws == 1);
	CHECK(host.announced.empty());
	CHECK(host.look->focus_returned_to_for_test() == "today-link");
}

TEST_CASE("live: Reload with nothing typed draws the task again in place", "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-reload"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	Wt::Core::observing_ptr<tasks::task_editor> before{host.look->editor()};
	REQUIRE(before);

	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	auto* const reload = button_in(host.root, "quick-look-reload");
	REQUIRE(reload != nullptr);
	reload->clicked().emit(Wt::WMouseEvent{});

	CHECK_FALSE(host.confirm->is_open());
	CHECK(host.dialog->is_open());
	auto* const after = host.look->editor();
	REQUIRE(after != nullptr);
	CHECK(after != before.get());
	CHECK(after->description_value() == "Use the new roller.");
	CHECK(text_of(host.root, "quick-look-changed").empty());
	CHECK(button_in(host.root, "quick-look-reload") == nullptr);
	// Not a close: the page behind is not redrawn.
	CHECK(host.redraws == 0);
	CHECK(host.viewed == 2);

	// The new drawing is the baseline: no note until the next change.
	host.look->live_check();
	CHECK(text_of(host.root, "quick-look-changed").empty());
	edit_elsewhere(db, id, "Use the newest roller.");
	host.look->live_check();
	CHECK(text_of(host.root, "quick-look-changed") ==
	      "This task was changed since you opened it. Reload it to see the change.");
}

TEST_CASE("live: Reload with something typed asks first", "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-reload-ask"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);
	editor->set_title_for_test("Half typed");

	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	auto* const reload = button_in(host.root, "quick-look-reload");
	REQUIRE(reload != nullptr);
	reload->clicked().emit(Wt::WMouseEvent{});

	auto* const question = dynamic_cast<ui::modal_dialog*>(host.confirm->findById("timeline-confirm"));
	REQUIRE(question != nullptr);
	CHECK(question->is_open());
	CHECK(question->title() == "Discard what you've entered?");
	CHECK(host.look->editor() == editor);

	auto* const keep = button_in(*host.confirm, "quick-look-reload-confirm-safe");
	REQUIRE(keep != nullptr);
	CHECK(keep->text().toUTF8() == "Keep editing");
	keep->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(question->is_open());
	CHECK(host.look->editor() == editor);
	CHECK(editor->title_value() == "Half typed");
	CHECK(button_in(host.root, "quick-look-reload") != nullptr);

	reload->clicked().emit(Wt::WMouseEvent{});
	auto* const discard = button_in(*host.confirm, "quick-look-reload-confirm-action");
	REQUIRE(discard != nullptr);
	CHECK(discard->text().toUTF8() == "Discard");
	CHECK(discard->hasStyleClass("button-destructive"));
	discard->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(question->is_open());
	REQUIRE(host.look->editor() != nullptr);
	CHECK(host.look->editor() != editor);
	CHECK(host.look->editor()->title_value() == "Fix the intake");
	CHECK(host.look->editor()->description_value() == "Use the new roller.");
	CHECK(host.dialog->is_open());
	CHECK(db.find_task(id)->title == "Fix the intake");
}

TEST_CASE("live: archived while Reload's question is open, the note is drawn once and the focus goes to Close",
          "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-archived-asking"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);
	editor->set_title_for_test("Half typed");

	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	auto* const reload = button_in(host.root, "quick-look-reload");
	REQUIRE(reload != nullptr);
	reload->clicked().emit(Wt::WMouseEvent{});
	auto* const question = dynamic_cast<ui::modal_dialog*>(host.confirm->findById("timeline-confirm"));
	REQUIRE(question != nullptr);
	REQUIRE(question->is_open());

	// A tick while the question is open finds the task archived.
	REQUIRE(db.archive_task(id, db.find_task(id)->version, 2).has_value());
	host.look->live_check();
	REQUIRE(host.look->notes_drawn_for_test() == 2);
	CHECK(button_in(host.root, "quick-look-reload") == nullptr);
	REQUIRE(button_in(host.root, "quick-look-archived-close") != nullptr);
	// Reload is gone: either answer's close focuses Close.
	CHECK(question->focus_after_for_test() == "quick-look-archived-close");

	SECTION("Discard")
	{
		auto* const discard = button_in(*host.confirm, "quick-look-reload-confirm-action");
		REQUIRE(discard != nullptr);
		discard->clicked().emit(Wt::WMouseEvent{});
	}
	SECTION("Keep editing")
	{
		auto* const keep = button_in(*host.confirm, "quick-look-reload-confirm-safe");
		REQUIRE(keep != nullptr);
		keep->clicked().emit(Wt::WMouseEvent{});
	}
	CHECK_FALSE(question->is_open());
	// Drawn once: the answer drew no second archived note.
	CHECK(host.look->notes_drawn_for_test() == 2);
	CHECK(text_of(host.root, "quick-look-archived") == "This task was archived since you opened it.");
	CHECK(button_in(host.root, "quick-look-archived-close") != nullptr);
	CHECK(host.look->editor() == editor);
	CHECK(editor->title_value() == "Half typed");
	CHECK(host.dialog->is_open());
}

TEST_CASE("live: the changed note goes once a save refused as stale has adopted the task", "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-stale-adopt"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);

	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	REQUIRE(button_in(host.root, "quick-look-reload") != nullptr);

	// Saved over the newer row: refused, and the editor adopts it.
	editor->set_title_for_test("Fix the intake now");
	editor->save_for_test();
	REQUIRE(editor->loaded_version() == db.find_task(id)->version);

	CHECK(text_of(host.root, "quick-look-changed").empty());
	CHECK(button_in(host.root, "quick-look-reload") == nullptr);

	// And a tick after says nothing; the next change elsewhere is said again.
	host.look->live_check();
	CHECK(text_of(host.root, "quick-look-changed").empty());
	edit_elsewhere(db, id, "Use the newest roller.");
	host.look->live_check();
	CHECK(text_of(host.root, "quick-look-changed") ==
	      "This task was changed since you opened it. Reload it to see the change.");
}

TEST_CASE("live: another question in the shared popup keeps its own way back when the task is archived",
          "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-other-question"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	host.look->editor()->set_title_for_test("Half typed");
	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	button_in(host.root, "quick-look-reload")->clicked().emit(Wt::WMouseEvent{});
	auto* const question = dynamic_cast<ui::modal_dialog*>(host.confirm->findById("timeline-confirm"));
	REQUIRE(question != nullptr);
	REQUIRE(question->is_open());

	// Reload's question closed by the server (no on_cancel), then another
	// question asked in the same popup.
	host.confirm->close();
	host.confirm->ask(ui::confirmation{.question     = "Delete this comment?",
	                                   .explanation  = "",
	                                   .safe_label   = "Cancel",
	                                   .action_label = "Delete",
	                                   .action_kind  = ui::button_kind::destructive,
	                                   .id           = "comment-delete",
	                                   .must_type    = std::nullopt,
	                                   .on_confirm   = {},
	                                   .on_cancel    = {},
	                                   .details      = {}},
	                  *host.anchor);
	REQUIRE(question->is_open());

	REQUIRE(db.archive_task(id, db.find_task(id)->version, 2).has_value());
	host.look->live_check();
	auto* const close = button_in(host.root, "quick-look-archived-close");
	REQUIRE(close != nullptr);
	// Not Reload's question: its close goes back where it was asked from.
	CHECK(question->focus_after_for_test() == host.anchor->id());
	CHECK(question->focus_after_for_test() != close->id());
}

TEST_CASE("live: the changed note taken away with the focus lost sends it to the editor's first control",
          "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-clear-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	REQUIRE(button_in(host.root, "quick-look-reload") != nullptr);
	CHECK(host.look->live_focus_target().empty());

	editor->set_title_for_test("Fix the intake now");
	editor->save_for_test();
	REQUIRE(button_in(host.root, "quick-look-reload") == nullptr);
	// Only while lost (the browser decides): Reload may have held it.
	REQUIRE(editor->first_control() != nullptr);
	CHECK(host.look->live_focus_target() == editor->first_control()->id());
}

TEST_CASE("live: a closed quick look checks nothing", "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-closed"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	bare_host host{db, users, coach()};
	host.look->live_check();
	host.look->open(id);
	host.browser_close();
	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	CHECK(host.look->notes_drawn_for_test() == 0);
	CHECK(host.redraws == 1);
}

TEST_CASE("live: a checklist ticked elsewhere is drawn in the open quick look, with no changed note",
          "[quick_look][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-live-checklist"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id        = db.create_task(minimal_task("Fix the intake"), 1);
	const auto     checklist = db.add_checklist(id, "Parts", 1).value();
	const auto     items     = db.add_items(checklist, {"Roller", "Belt"}).value();

	bare_host host{db, users, coach()};
	host.look->open(id);
	REQUIRE(host.look->editor() != nullptr);
	const auto box_id = "checklist-item-" + std::to_string(items[0]) + "-box";
	auto*      box    = dynamic_cast<Wt::WCheckBox*>(host.root.findById(box_id));
	REQUIRE(box != nullptr);
	CHECK_FALSE(box->isChecked());

	REQUIRE(db.set_ticked(items[0], true, 2).has_value());
	host.look->live_check();

	box = dynamic_cast<Wt::WCheckBox*>(host.root.findById(box_id));
	REQUIRE(box != nullptr);
	CHECK(box->isChecked());
	CHECK(text_of(host.root, "checklist-" + std::to_string(checklist) + "-count") == "1 of 2");
	CHECK(host.look->notes_drawn_for_test() == 0);
	CHECK(toasts.said().empty());
}

TEST_CASE("Create copy in the quick look redraws the host and keeps the look open", "[quick_look][copy]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-copy"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id    = db.create_task(minimal_task("Fix the intake"), 1);
	const auto     count = db.list_tasks(true).size();

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);
	REQUIRE(editor->has_copy_control());
	editor->open_copy_for_test();
	REQUIRE(editor->copy_dialog_open_for_test());
	REQUIRE(editor->copy_form_for_test() != nullptr);
	editor->copy_form_for_test()->create_for_test(false);

	CHECK(db.list_tasks(true).size() == count + 1);
	CHECK(host.redraws == 1);
	CHECK(host.dialog->is_open());
	CHECK(host.look->editor() == editor);
	CHECK_FALSE(editor->copy_dialog_open_for_test());
	CHECK(toasts.shows("Copied as “Copy of Fix the intake”."));
}

TEST_CASE("a pending checklist item is unsaved work in the quick look until Save writes it",
          "[quick_look][checklists]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"quick-look-pending-item"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id        = db.create_task(minimal_task("Fix the intake"), 1);
	const auto     checklist = db.add_checklist(id, "Parts", 1).value();

	bare_host host{db, users, coach()};
	host.look->open(id);
	auto* const editor = host.look->editor();
	REQUIRE(editor != nullptr);
	auto* const panel = dynamic_cast<tasks::checklist_panel*>(host.root.findById("task-checklists"));
	REQUIRE(panel != nullptr);
	panel->type_new_item_for_test(checklist, "Roller");
	panel->add_item_for_test(checklist);
	CHECK(db.checklists_for(id).front().items.empty());
	// Closing asks (has_unsaved_work), and so does Reload.
	CHECK(editor->has_unsaved_work());
	CHECK(editor->unsaved_text_for_test() == "Unsaved changes: 1 checklist item.");
	edit_elsewhere(db, id, "Use the new roller.");
	host.look->live_check();
	auto* const reload = button_in(host.root, "quick-look-reload");
	REQUIRE(reload != nullptr);
	reload->clicked().emit(Wt::WMouseEvent{});
	auto* const question = dynamic_cast<ui::modal_dialog*>(host.confirm->findById("timeline-confirm"));
	REQUIRE(question != nullptr);
	CHECK(question->is_open());
	button_in(*host.confirm, "quick-look-reload-confirm-safe")->clicked().emit(Wt::WMouseEvent{});

	editor->save_for_test();
	REQUIRE(db.checklists_for(id).front().items.size() == 1);
	CHECK(db.checklists_for(id).front().items.front().text == "Roller");
	CHECK_FALSE(editor->has_unsaved_work());
	CHECK(toasts.said() == "Saved.");
}
