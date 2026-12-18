// test_copy_task_form — copying a task (spec 2026-12-17-checklists-copy-search-
// design.md, Part 2): the form that asks which parts come with the copy, in its
// popup or on /tasks/<id>/copy, and the refusals it says at the press.
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/copy_task_form.hpp"
#include "tasks/new_task_form.hpp"
#include "tasks/task_db.hpp"
#include "tasks/task_editor.hpp"
#include "tasks/tasks_routes.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/status_region.hpp"
#include "actor_check_fixture.hpp"
#include "tasks_test_fixture.hpp"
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

	long long make_user(auth::user_db& users, const std::string& login, const std::string& name, auth::role r)
	{
		const auto made = users.create_user(login, name, r, auth::actor::system());
		REQUIRE(made.has_value());
		return made->user_id;
	}

	// What a created_fn was told.
	struct created_call
	{
		long long   id{0};
		bool        open{false};
		std::string title;
	};

	struct form_fixture
	{
		temp_db        file;
		tasks::task_db db;
		auth::user_db  users;
		long long      coach;
		long long      sam;
		long long      mechanical;
		long long      source;
		long long      blocker{0};

		explicit form_fixture(const std::string& stem):
		  file{stem},
		  db{file.path()},
		  users{file.path()},
		  coach{make_user(users, "coach_login", "Cass Reyes", auth::role::coach)},
		  sam{make_user(users, "sam_login", "Sam Lee", auth::role::student)},
		  mechanical{db.create_type("Mechanical", "#336699").value()},
		  source{db.create_task(minimal_task("Pack the crate"), coach)}
		{
		}

		// Every part a copy can carry: a type, a description, a checklist,
		// an assignee and a live blocker.
		void fill()
		{
			tasks::update_fields f;
			f.title        = "Pack the crate";
			f.description  = "Everything in the crate.";
			f.type_id      = mechanical;
			f.assignee_ids = {sam};
			REQUIRE(db.update_task(source, f, db.find_task(source)->version, coach).has_value());
			const auto list = db.add_checklist(source, "Shopping", coach);
			REQUIRE(list.has_value());
			REQUIRE(db.add_items(*list, {"Bolts", "Nuts"}).has_value());
			blocker = db.create_task(minimal_task("Order bearings"), coach);
			REQUIRE(db.add_blocker(source, blocker, coach).has_value());
		}

		tasks::new_task_context context(ui::actor_check check, long long viewer)
		{
			return tasks::new_task_context{
			  .db = db, .users = users, .capabilities = check().value_or(0), .check = check, .viewer_id = viewer};
		}

		tasks::new_task_context coach_context()
		{
			return context(fixed_actor(auth::capabilities_for(auth::role::coach)), coach);
		}

		std::size_t task_count() { return db.list_tasks(true).size(); }
	};

	// A popup's form: the status region and the form in one container, the
	// callback recording what it was told.
	struct popup_form
	{
		status_region               status;
		std::optional<created_call> called;
		tasks::copy_task_form*      form{nullptr};

		popup_form(Wt::WApplication& app, tasks::new_task_context ctx, long long source)
		{
			auto* const box = app.root()->addNew<Wt::WContainerWidget>();
			status.attach(box, "copy-test-summary");
			form = box->addNew<tasks::copy_task_form>(
			  ctx, source, tasks::copy_form_mode::popup, status,
			  [this](long long id, bool open, const std::string& title) { called = created_call{id, open, title}; });
		}

		std::string summary() const { return status.summary()->text().toUTF8(); }
	};

	// The task page's editor for `viewer` holding `held`, in the app's root
	// (so a popup's open and a toast reach the page).
	tasks::task_editor* page_editor(Wt::WApplication& app, form_fixture& fx, long long id, auth::capability_set held,
	                                long long viewer)
	{
		return app.root()->addNew<tasks::task_editor>(fx.db, id, tasks::permissions_for(held, fx.db.settings()), held,
		                                              fixed_actor(held), viewer, fx.users);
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

TEST_CASE("the form offers only the parts the source has, with their words", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-form-parts"};
	fx.fill();

	popup_form p{app, fx.coach_context(), fx.source};
	using tasks::copy_part;
	for(const auto part:
	    {copy_part::type, copy_part::description, copy_part::checklists, copy_part::assignees, copy_part::blockers})
	{
		CHECK(p.form->part_shown_for_test(part));
	}
	CHECK(p.form->part_label_for_test(copy_part::type) == "Type: Mechanical");
	CHECK(p.form->part_label_for_test(copy_part::description) == "Description");
	CHECK(p.form->part_label_for_test(copy_part::checklists) == "Checklists (1), every box unticked");
	CHECK(p.form->part_label_for_test(copy_part::assignees) == "Assignees: Sam Lee");
	CHECK(p.form->part_label_for_test(copy_part::blockers) == "Blocked by: Order bearings");
	CHECK(p.form->title_control()->valueText().toUTF8() == "Copy of Pack the crate");

	const auto html = render(*p.form);
	CHECK(html.find("id=\"copy-title\"") != std::string::npos);
	CHECK(html.find("id=\"copy-column\"") != std::string::npos);
	// The switches' defaults: on, on, on, off, off.
	const auto checked = [&html](const std::string& id) {
		const auto at  = html.find("id=\"" + id + "\"");
		const auto end = html.find('>', at);
		REQUIRE(at != std::string::npos);
		return html.substr(at, end - at).find("checked") != std::string::npos;
	};
	CHECK(checked("copy-type"));
	CHECK(checked("copy-description"));
	CHECK(checked("copy-checklists"));
	CHECK_FALSE(checked("copy-assignees"));
	CHECK_FALSE(checked("copy-blockers"));
	// Cancel first, the act last.
	CHECK(html.find("id=\"copy-cancel\"") < html.find("id=\"copy-create-open\""));
	CHECK(html.find("id=\"copy-create-open\"") < html.find("id=\"copy-create\""));
	CHECK(html.find("data-dialog-action=\"request-close\"") != std::string::npos);

	// A bare source shows none.
	const auto bare = fx.db.create_task(minimal_task("Sweep"), fx.coach);
	popup_form b{app, fx.coach_context(), bare};
	for(const auto part:
	    {copy_part::type, copy_part::description, copy_part::checklists, copy_part::assignees, copy_part::blockers})
	{
		CHECK_FALSE(b.form->part_shown_for_test(part));
	}
}

TEST_CASE("Create copy makes the copy with the chosen parts and says so", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-form-create"};
	fx.fill();

	popup_form p{app, fx.coach_context(), fx.source};
	p.form->set_part_for_test(tasks::copy_part::description, false);
	p.form->set_part_for_test(tasks::copy_part::assignees, true);
	p.form->set_column_for_test(tasks::status::in_progress);
	p.form->create_for_test(false);

	REQUIRE(p.called.has_value());
	CHECK_FALSE(p.called->open);
	CHECK(p.called->title == "Copy of Pack the crate");
	const auto copy = fx.db.find_task(p.called->id);
	REQUIRE(copy.has_value());
	CHECK(copy->title == "Copy of Pack the crate");
	CHECK(copy->description.empty());
	CHECK(copy->type_id == fx.mechanical);
	CHECK(copy->task_status == tasks::status::in_progress);
	CHECK(copy->assignee_ids == std::vector<long long>{fx.sam});
	CHECK(fx.db.checklists_for(copy->id).size() == 1);
	CHECK(fx.db.blockers_of(copy->id).empty());
	CHECK(p.form->spent());

	// "and open" tells the host so.
	popup_form o{app, fx.coach_context(), fx.source};
	o.form->set_title_for_test("  Spare crate  ");
	o.form->create_for_test(true);
	REQUIRE(o.called.has_value());
	CHECK(o.called->open);
	CHECK(o.called->title == "Spare crate");
	CHECK(fx.db.find_task(o.called->id)->title == "Spare crate");
}

TEST_CASE("a blank title is refused on the field", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-form-blank"};
	const auto                 count = fx.task_count();

	popup_form p{app, fx.coach_context(), fx.source};
	p.form->set_title_for_test("   ");
	p.form->create_for_test(false);
	CHECK(p.form->title_error_for_test() == "Title is required.");
	CHECK(p.summary() == "The copy was not made. Check the fields marked below.");
	CHECK_FALSE(p.called.has_value());
	CHECK(fx.task_count() == count);
	CHECK_FALSE(p.form->spent());
}

TEST_CASE("a press after create_tasks was taken away is refused", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-form-grant"};
	const auto                 admin = make_user(fx.users, "admin_login", "Ada Admin", auth::role::admin);
	REQUIRE(fx.users.set_task_creator(auth::actor::user(admin), fx.sam, true));
	const auto count = fx.task_count();

	// The re-check reads the account as it is now, as production's does.
	auth::user_db&        users = fx.users;
	const long long       sam   = fx.sam;
	const ui::actor_check check = [&users, sam] { return users.session_capabilities_of(sam); };
	popup_form            p{app, fx.context(check, sam), fx.source};

	REQUIRE(fx.users.set_task_creator(auth::actor::user(admin), fx.sam, false));
	p.form->create_for_test(false);
	CHECK(p.summary() == "You are no longer permitted to create tasks.");
	CHECK_FALSE(p.called.has_value());
	CHECK(fx.task_count() == count);
}

TEST_CASE("a source archived after the form was drawn still copies", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-form-archived"};

	popup_form p{app, fx.coach_context(), fx.source};
	REQUIRE(fx.db.archive_task(fx.source, fx.db.find_task(fx.source)->version, fx.coach).has_value());
	p.form->create_for_test(false);
	REQUIRE(p.called.has_value());
	const auto copy = fx.db.find_task(p.called->id);
	REQUIRE(copy.has_value());
	CHECK_FALSE(copy->is_archived);
}

TEST_CASE("a source gone after the form was drawn says so", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-form-gone"};

	popup_form p{app, fx.coach_context(), fx.source};
	const auto count = fx.task_count();
	{
		Wt::Dbo::Transaction t{fx.db.session_for_test()};
		fx.db.session_for_test().execute("delete from task where id = ?").bind(fx.source);
		t.commit();
	}
	p.form->create_for_test(false);
	CHECK(p.summary() == "That task no longer exists.");
	CHECK_FALSE(p.called.has_value());
	CHECK(fx.task_count() == count - 1);
}

TEST_CASE("a second press of the same form makes no second copy", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-form-twice"};
	const auto                 count = fx.task_count();

	popup_form p{app, fx.coach_context(), fx.source};
	p.form->create_for_test(false);
	p.called.reset();
	p.form->create_for_test(false);
	p.form->create_for_test(true);
	CHECK(fx.task_count() == count + 1);
	CHECK_FALSE(p.called.has_value());
	CHECK(p.form->spent());
}

TEST_CASE("without scripts the page's switches read an untick", "[copy_task_form]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	form_fixture                fx{"copy-form-page"};
	fx.fill();

	auto* const page = app.root()->addNew<tasks::copy_task_page>(fx.coach_context(), fx.source);
	auto* const form = find_by_id<tasks::copy_task_form>(*page, "copy-task-form");
	REQUIRE(form != nullptr);
	CHECK(form->title_control()->attributeValue("autofocus") == "autofocus");
	const auto html = render(*page);
	CHECK(html.find("Back to Pack the crate") != std::string::npos);
	CHECK(html.find("id=\"copy-task-summary\"") != std::string::npos);
	// Cancel is a link back to the source.
	CHECK(html.find("id=\"copy-cancel\"") != std::string::npos);
	CHECK(html.find("data-dialog-action") == std::string::npos);

	form->set_part_for_test(tasks::copy_part::checklists, false);
	const auto before = fx.task_count();
	click(*page, "copy-create");
	REQUIRE(fx.task_count() == before + 1);
	const auto tasks_now = fx.db.list_tasks(true);
	long long  copy_id   = 0;
	for(const auto& t: tasks_now)
	{
		copy_id = std::max(copy_id, t.id);
	}
	CHECK(fx.db.find_task(copy_id)->title == "Copy of Pack the crate");
	CHECK(fx.db.checklists_for(copy_id).empty());

	auto* const fresh = find_by_id<tasks::copy_task_form>(*page, "copy-task-form");
	REQUIRE(fresh != nullptr);
	CHECK_FALSE(fresh->spent());
	CHECK(fresh->title_control()->attributeValue("autofocus") == "autofocus");
	CHECK(toasts.shows("Copied as “Copy of Pack the crate”."));
}

TEST_CASE("the task page's menu offers Copy… to a coach and opens the popup over it",
          "[copy_task_form][copy_menu]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	form_fixture                fx{"copy-menu-coach"};

	auto* const editor = page_editor(app, fx, fx.source, auth::capabilities_for(auth::role::coach), fx.coach);
	REQUIRE(editor->has_copy_control());
	// The menu's items are drawn once it is open.
	editor->press_more_for_test();
	const auto html = render(*editor);
	// Copy… first in the menu, before Archive this task….
	REQUIRE(html.find("id=\"task-copy\"") != std::string::npos);
	CHECK(html.find("id=\"task-copy\"") < html.find("id=\"archive-toggle\""));
	CHECK(html.find("id=\"task-copy-dialog\"") != std::string::npos);
	CHECK_FALSE(editor->copy_dialog_open_for_test());
	CHECK(editor->copy_form_for_test() == nullptr);

	editor->open_copy_for_test();
	CHECK_FALSE(editor->more_menu_open_for_test());
	CHECK(editor->copy_dialog_open_for_test());
	// However it closes, the focus goes back to the "⋯": the item that opened
	// it is hidden with the menu.
	auto* const dialog = dynamic_cast<ui::modal_dialog*>(app.root()->findById("task-copy-dialog"));
	REQUIRE(dialog != nullptr);
	CHECK(dialog->focus_after_for_test() == "task-more");
	REQUIRE(editor->copy_form_for_test() != nullptr);
	CHECK(editor->copy_form_for_test()->title_control()->valueText().toUTF8() == "Copy of Pack the crate");
	// The whole title is selected for retyping by the browser
	// (WLineEdit::setSelection sends JavaScript; selectionStart() reads what
	// the browser reports back), so task-copy.spec.ts checks it.
	CHECK(render(*editor).find("Copy of") != std::string::npos);
}

TEST_CASE("an archived task's menu offers Copy…", "[copy_task_form][copy_menu]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-menu-archived"};
	REQUIRE(fx.db.archive_task(fx.source, fx.db.find_task(fx.source)->version, fx.coach).has_value());

	auto* const editor = page_editor(app, fx, fx.source, auth::capabilities_for(auth::role::coach), fx.coach);
	CHECK(editor->has_copy_control());
	editor->open_copy_for_test();
	CHECK(editor->copy_dialog_open_for_test());
}

TEST_CASE("a review task and a member without create_tasks get no Copy…", "[copy_task_form][copy_menu]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-menu-none"};

	// A student without the grant.
	auto* const student = page_editor(app, fx, fx.source, auth::capabilities_for(auth::role::student), fx.sam);
	CHECK_FALSE(student->has_copy_control());
	CHECK(render(*student).find("task-copy") == std::string::npos);

	// A review task, for a coach.
	const auto review =
	  fx.db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", fx.coach, {fx.coach});
	REQUIRE(review.has_value());
	auto* const coach = page_editor(app, fx, review->id, auth::capabilities_for(auth::role::coach), fx.coach);
	CHECK_FALSE(coach->has_copy_control());
	CHECK(render(*coach).find("task-copy") == std::string::npos);
}

TEST_CASE("Create copy from the page closes the popup, says so and stays", "[copy_task_form][copy_menu]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	form_fixture                fx{"copy-menu-create"};
	const auto                  count = fx.task_count();
	const auto                  path  = app.internalPath();

	auto* const editor = page_editor(app, fx, fx.source, auth::capabilities_for(auth::role::coach), fx.coach);
	editor->open_copy_for_test();
	REQUIRE(editor->copy_form_for_test() != nullptr);
	editor->copy_form_for_test()->create_for_test(false);
	CHECK(fx.task_count() == count + 1);
	CHECK_FALSE(editor->copy_dialog_open_for_test());
	CHECK(toasts.shows("Copied as “Copy of Pack the crate”."));
	CHECK(app.internalPath() == path);
}

TEST_CASE("Create copy and open from the page goes to the copy", "[copy_task_form][copy_menu]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	form_fixture               fx{"copy-menu-open"};

	auto* const editor = page_editor(app, fx, fx.source, auth::capabilities_for(auth::role::coach), fx.coach);
	editor->open_copy_for_test();
	REQUIRE(editor->copy_form_for_test() != nullptr);
	editor->copy_form_for_test()->create_for_test(true);
	long long copy_id = 0;
	for(const auto& t: fx.db.list_tasks(true))
	{
		copy_id = std::max(copy_id, t.id);
	}
	REQUIRE(copy_id != fx.source);
	CHECK(app.internalPath() == tasks::task_path(copy_id));
}

TEST_CASE("without scripts Copy… is a link to the copy page", "[copy_task_form][copy_menu]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	form_fixture     fx{"copy-menu-nojs"};

	auto* const editor = page_editor(app, fx, fx.source, auth::capabilities_for(auth::role::coach), fx.coach);
	CHECK(editor->has_copy_control());
	const auto html = render(*editor);
	const auto tag  = tag_with_id(html, "task-copy");
	REQUIRE_FALSE(tag.empty());
	CHECK(tag.find("tasks/" + std::to_string(fx.source) + "/copy\"") != std::string::npos);
	CHECK(html.find("id=\"task-copy\"") < html.find("id=\"archive-toggle\""));
}

TEST_CASE("Copy… is never drawn without the popup it opens", "[copy_task_form][copy_menu]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	form_fixture                fx{"copy-menu-no-popup"};

	// Drawn for someone without create_tasks (no copy popup is built), whose
	// re-check at a later press reads a coach: a save adopts the fresh
	// permissions, and an archive then rebuilds the page and its menu.
	const auto held    = auth::capabilities_for(auth::role::coach);
	auto       drawn   = tasks::permissions_for(held, fx.db.settings());
	drawn.create_tasks = false;
	auto* const editor =
	  app.root()->addNew<tasks::task_editor>(fx.db, fx.source, drawn, held, fixed_actor(held), fx.coach, fx.users);
	REQUIRE_FALSE(editor->has_copy_control());
	editor->set_title_for_test("Pack the big crate");
	editor->save_for_test();
	editor->press_archive_for_test();
	REQUIRE(fx.db.find_task(fx.source)->is_archived);
	editor->press_more_for_test();

	CHECK_FALSE(editor->has_copy_control());
	CHECK(render(*editor).find("id=\"task-copy\"") == std::string::npos);
}
