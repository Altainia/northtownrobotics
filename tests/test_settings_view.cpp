#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WAnchor.h>
#include <Wt/WCheckBox.h>
#include <regex>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cctype>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/activity_feed.hpp"
#include "tasks/attachment_guard.hpp"
#include "tasks/settings_view.hpp"
#include "widgets/modal_dialog.hpp"
#include "actor_check_fixture.hpp"
#include "tasks_test_fixture.hpp"
#include "request_limit_guard.hpp"
#include "toast_capture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	template<class T>
	void collect(Wt::WWidget* w, std::vector<T*>& out)
	{
		if(auto* const hit = dynamic_cast<T*>(w))
		{
			out.push_back(hit);
		}
		if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(w))
		{
			for(int i = 0; i < c->count(); ++i)
			{
				collect<T>(c->widget(i), out);
			}
		}
	}

	std::vector<std::string> button_texts(Wt::WWidget& root)
	{
		std::vector<Wt::WPushButton*> buttons;
		collect<Wt::WPushButton>(&root, buttons);
		std::vector<std::string> out;
		for(auto* const b: buttons)
		{
			out.push_back(b->text().toUTF8());
		}
		return out;
	}

	bool has(const std::vector<std::string>& texts, const std::string& wanted)
	{
		return std::ranges::find(texts, wanted) != texts.end();
	}

	// An anchor whose href ends with `path` (page links are bookmarkUrl
	// URLs, relative to the test application's deployment path).
	Wt::WAnchor* anchor_to(Wt::WWidget& root, const std::string& path)
	{
		std::vector<Wt::WAnchor*> anchors;
		collect<Wt::WAnchor>(&root, anchors);
		for(auto* const a: anchors)
		{
			const auto url = a->link().type() == Wt::LinkType::Url ? a->link().url() : std::string{};
			if(!url.empty() && ("/" + url == path || url == path || url.ends_with(path)))
			{
				return a;
			}
		}
		return nullptr;
	}

	std::string lower(std::string text)
	{
		std::ranges::transform(text, text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return text;
	}

	long long add_task(tasks::task_db& db, const std::string& title, long long type_id)
	{
		auto fields    = minimal_task(title);
		fields.type_id = type_id;
		return db.create_task(fields, 1);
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

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), /*actor_id=*/1};

	CHECK_FALSE(view.toggle_checked("allow_member_move_columns"));
	CHECK(view.toggle_checked("allow_abandon"));
}

TEST_CASE("saving a toggle persists it and records one audit row")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-save"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 4};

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

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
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

	auto next          = db.settings();
	next.allow_abandon = false;
	REQUIRE(db.update_settings(next, 2) == 1);

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	const auto           html = render(view);
	CHECK(html.find("Members may remove themselves from a task: ") != std::string::npos);
	// The words, never the stored field name in a cell.
	CHECK(html.find(">allow_abandon<") == std::string::npos);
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
	const auto admin = users.create_user("admin", "Admin Actor", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());
	const auto member =
	  users.create_user("rchen", "Riley Chen", auth::role::student, auth::actor::user(admin->user_id));
	REQUIRE(member.has_value());

	auto next          = db.settings();
	next.allow_abandon = false;
	REQUIRE(db.update_settings(next, member->user_id) == 1);

	const tasks::settings_view::actor_lookup lookup = [&users](long long actor_id) -> std::optional<std::string> {
		const auto found = users.find_user_by_id(actor_id);
		return found.has_value() ? std::optional<std::string>{found->display_name} : std::nullopt;
	};

	{
		tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1, lookup};
		CHECK(render(view).find("Riley Chen") != std::string::npos);
	}

	REQUIRE(users.remove_user(member->user_id, auth::actor::user(admin->user_id)) == auth::admin_error::none);

	{
		tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1, lookup};
		const auto           html = render(view);
		CHECK(html.find("a removed member") != std::string::npos);
		CHECK(html.find("Riley Chen") == std::string::npos);
	}
}


TEST_CASE("the permissions card: the five toggles in the spec's words, and Save permissions")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-card"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	const auto           html = render(view);

	CHECK(html.find("What members may do") != std::string::npos);
	CHECK(html.find("Coaches and admins can always do all of these.") != std::string::npos);
	for(const auto* const text: {
	      "Move tasks between columns",
	      "Drag a card to another column, or use ⋯ on it or Status on the task.",
	      "Take an unassigned task",
	      "Add themselves to a task nobody holds yet.",
	      "Join an assigned task",
	      "Add themselves alongside the people already on it.",
	      "Remove themselves from a task",
	      "Step off a task they were assigned to.",
	      "Edit task details",
	      "Change the title, description, type and dates.",
	    })
	{
		CAPTURE(text);
		CHECK(html.find(text) != std::string::npos);
	}

	const std::regex switches{"<input[^>]*role=\"switch\"[^>]*>"};
	CHECK(std::distance(std::sregex_iterator(html.begin(), html.end(), switches), std::sregex_iterator{}) == 5);

	const auto buttons = button_texts(view);
	CHECK(has(buttons, "Save permissions"));
	CHECK_FALSE(has(buttons, "Save"));
}

TEST_CASE("the types table: chip, how many tasks use it, Edit and Delete…")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-types-table"};
	tasks::task_db db{file.path()};

	const auto mech     = db.create_type("Mechanical", "#5b7fd6");
	const auto business = db.create_type("Business", "#7a6a55");
	const auto unused   = db.create_type("Outreach", "#c2459b");
	REQUIRE(mech.has_value());
	REQUIRE(business.has_value());
	REQUIRE(unused.has_value());
	add_task(db, "Gearbox", *mech);
	add_task(db, "Chassis", *mech);
	add_task(db, "Drive", *mech);
	add_task(db, "Budget", *business);
	const auto archived = add_task(db, "Old budget", *business);
	const auto task     = db.find_task(archived);
	REQUIRE(task.has_value());
	REQUIRE(db.archive_task(archived, task->version, 1).has_value());

	const auto counts = tasks::type_usage_counts(db);
	REQUIRE(counts.contains(*mech));
	CHECK(counts.at(*mech).total == 3);
	CHECK(counts.at(*mech).archived == 0);
	CHECK(counts.at(*business).total == 2);
	CHECK(counts.at(*business).archived == 1);
	CHECK_FALSE(counts.contains(*unused));

	CHECK(tasks::type_usage_text({0, 0}) == "0 tasks");
	CHECK(tasks::type_usage_text({1, 0}) == "1 task");
	CHECK(tasks::type_usage_text({3, 0}) == "3 tasks");
	CHECK(tasks::type_usage_text({4, 2}) == "4 tasks, 2 archived");

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	const auto           html = render(view);
	CHECK(html.find("<caption") != std::string::npos);
	CHECK(html.find("Task types") != std::string::npos);
	CHECK(html.find("Tasks using it") != std::string::npos);
	CHECK(html.find("3 tasks") != std::string::npos);
	CHECK(html.find("2 tasks, 1 archived") != std::string::npos);
	CHECK(html.find("0 tasks") != std::string::npos);
	// The chip: the type's name as text, its color as the border.
	CHECK(html.find("--card-type-color: #5b7fd6") != std::string::npos);

	const auto buttons = button_texts(view);
	CHECK(has(buttons, "+ Add a type"));
	CHECK(std::ranges::count(buttons, std::string{"Edit"}) == 3);
	CHECK(std::ranges::count(buttons, std::string{"Delete…"}) == 3);

	// The accessible name starts with the visible "Delete…" (WCAG 2.5.3),
	// then says which type, as "Edit Mechanical" does.
	std::vector<Wt::WPushButton*> pushes;
	collect<Wt::WPushButton>(&view, pushes);
	const auto named = std::ranges::find_if(
	  pushes, [&](auto* b) { return b->id() == "tasks-settings-delete-" + std::to_string(*mech); });
	REQUIRE(named != pushes.end());
	CHECK((*named)->attributeValue("aria-label").toUTF8() == "Delete… Mechanical");
}

TEST_CASE("without JavaScript, Add, Edit and Delete… are links to their pages")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	temp_db        file{"settings-types-links"};
	tasks::task_db db{file.path()};
	const auto     mech = db.create_type("Mechanical", "#5b7fd6");
	REQUIRE(mech.has_value());

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};

	auto* const add = anchor_to(view, "/tasks/settings/types/new");
	REQUIRE(add != nullptr);
	CHECK(add->text().toUTF8() == "+ Add a type");
	// A page link, never this tab's session.
	CHECK(add->link().url().find("wtd=") == std::string::npos);
	auto* const edit = anchor_to(view, "/tasks/settings/types/" + std::to_string(*mech));
	REQUIRE(edit != nullptr);
	CHECK(edit->text().toUTF8() == "Edit");
	auto* const remove = anchor_to(view, "/tasks/settings/types/" + std::to_string(*mech) + "/delete");
	REQUIRE(remove != nullptr);
	CHECK(remove->text().toUTF8() == "Delete…");
	CHECK(remove->attributeValue("aria-label").toUTF8() == "Delete… Mechanical");
	// Words, never a button that cannot work.
	CHECK_FALSE(has(button_texts(view), "+ Add a type"));
	CHECK_FALSE(has(button_texts(view), "Edit"));
}

TEST_CASE("Add opens the popup with Name, a color picker, the hex code and a chip preview")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"settings-add-popup"};
	tasks::task_db              db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	CHECK_FALSE(view.dialog_open_for_test());
	view.open_add_type_for_test();
	REQUIRE(view.dialog_open_for_test());
	auto* const form = view.type_form_for_test();
	REQUIRE(form != nullptr);

	const auto html = render(view);
	CHECK(html.find("type=\"color\"") != std::string::npos);
	CHECK(html.find("Hex code") != std::string::npos);
	CHECK(html.find("Preview") != std::string::npos);

	// The picker and the hex text follow each other, and the chip both.
	form->set_name_for_test("Programming");
	CHECK(form->preview_name_for_test() == "Programming");
	form->pick_color_for_test("#2e9e6b");
	CHECK(form->hex_for_test() == "#2e9e6b");
	CHECK(form->preview_color_for_test() == "#2e9e6b");
	form->type_hex_for_test("#ABC");
	CHECK(form->picker_for_test() == "#aabbcc");
	CHECK(form->preview_color_for_test() == "#ABC");
	// Text that is not a color yet leaves the preview where it was.
	form->type_hex_for_test("#12");
	CHECK(form->preview_color_for_test() == "#ABC");

	form->type_hex_for_test("#2e9e6b");
	form->save_for_test();
	CHECK_FALSE(view.dialog_open_for_test());
	const auto types = db.list_types();
	REQUIRE(types.size() == 1);
	CHECK(types.front().name == "Programming");
	CHECK(types.front().color == "#2e9e6b");
	CHECK(toasts.said() == "Type added.");
	CHECK(render(view).find("Programming") != std::string::npos);
}

TEST_CASE("a refused add keeps the popup open and marks the field")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-add-refused"};
	tasks::task_db db{file.path()};
	REQUIRE(db.create_type("Mechanical", "#5b7fd6").has_value());

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};

	view.open_add_type_for_test();
	auto* form = view.type_form_for_test();
	form->set_name_for_test("mechanical");
	form->save_for_test();
	CHECK(view.dialog_open_for_test());
	CHECK(form->name_error_for_test() == "A type with this name already exists.");

	form->set_name_for_test("   ");
	form->save_for_test();
	CHECK(form->name_error_for_test() == "Enter a name.");

	form->set_name_for_test("Electrical");
	form->type_hex_for_test("red");
	form->save_for_test();
	CHECK(view.dialog_open_for_test());
	CHECK(form->color_error_for_test() == "Enter a color as #rgb or #rrggbb.");
	CHECK(db.list_types().size() == 1);
}

TEST_CASE("Edit renames and recolors a type through update_type")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"settings-edit"};
	tasks::task_db              db{file.path()};
	const auto                  mech = db.create_type("Mechanical", "#5b7fd6");
	REQUIRE(mech.has_value());
	const auto task_id = add_task(db, "Gearbox", *mech);

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	view.open_edit_type_for_test(*mech);
	REQUIRE(view.dialog_open_for_test());
	auto* const form = view.type_form_for_test();
	REQUIRE(form != nullptr);
	CHECK(form->name() == "Mechanical");
	CHECK(form->color() == "#5b7fd6");
	CHECK(form->picker_for_test() == "#5b7fd6");

	form->set_name_for_test("Mechanisms");
	form->pick_color_for_test("#d68a1f");
	form->save_for_test();

	CHECK_FALSE(view.dialog_open_for_test());
	const auto types = db.list_types();
	REQUIRE(types.size() == 1);
	CHECK(types.front().id == *mech);
	CHECK(types.front().name == "Mechanisms");
	CHECK(types.front().color == "#d68a1f");
	// The task keeps its type, under the new name.
	CHECK(db.find_task(task_id)->type_id == *mech);
	CHECK(toasts.said() == "Type saved.");
	CHECK(render(view).find("Mechanisms") != std::string::npos);
}

TEST_CASE("save_type creates or updates, refusing what create_type and update_type refuse")
{
	temp_db        file{"settings-save-type"};
	tasks::task_db db{file.path()};

	const auto created = tasks::save_type(db, std::nullopt, "Mechanical", "#5b7fd6");
	REQUIRE(created.has_value());
	REQUIRE(tasks::save_type(db, std::nullopt, "Outreach", "#c2459b").has_value());

	CHECK(tasks::save_type(db, *created, "Mech", "#000").has_value());
	CHECK(db.list_types().front().name == "Mech");
	CHECK(tasks::save_type(db, *created, "outreach", "#000").error() == tasks::task_type_error::duplicate_name);
	CHECK(tasks::save_type(db, *created, "", "#000").error() == tasks::task_type_error::invalid_name);
	CHECK(tasks::save_type(db, *created, "Mech", "#00").error() == tasks::task_type_error::invalid_color);
	CHECK(tasks::save_type(db, 9999, "Ghost", "#000").error() == tasks::task_type_error::not_found);
}

TEST_CASE("Delete… asks first, naming how many tasks use the type, then keeps today's rule")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"settings-delete"};
	tasks::task_db              db{file.path()};
	const auto                  business = db.create_type("Business", "#7a6a55");
	REQUIRE(business.has_value());
	const auto kept = add_task(db, "Budget", *business);
	add_task(db, "Sponsors", *business);
	const auto archived = add_task(db, "Old budget", *business);
	REQUIRE(db.archive_task(archived, db.find_task(archived)->version, 1).has_value());

	CHECK(tasks::delete_type_sentence("Business", {3, 1}).find("3 tasks, 1 archived") != std::string::npos);
	CHECK(tasks::delete_type_sentence("Business", {3, 1}).find("“Business”") != std::string::npos);

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	view.open_delete_type_for_test(*business);
	// Asked in the screen's confirmation popup, not the Add / Edit one.
	auto* const confirm = dynamic_cast<ui::modal_dialog*>(view.findById("type-confirm"));
	REQUIRE(confirm != nullptr);
	CHECK(confirm->is_open());
	CHECK_FALSE(view.dialog_open_for_test());
	CHECK(confirm->title() == "Delete this type?");
	// Nothing is deleted by asking.
	CHECK(db.list_types().size() == 1);
	const auto text = render(*confirm);
	CHECK(text.find("“Business”") != std::string::npos);
	CHECK(text.find("3 tasks, 1 archived") != std::string::npos);
	auto* const safe   = dynamic_cast<Wt::WPushButton*>(view.findById("type-delete-safe"));
	auto* const action = dynamic_cast<Wt::WPushButton*>(view.findById("type-delete-action"));
	REQUIRE(safe != nullptr);
	REQUIRE(action != nullptr);
	CHECK(safe->text().toUTF8() == "Cancel");
	CHECK(action->text().toUTF8() == "Delete type");
	CHECK(action->hasStyleClass("button-destructive"));

	// Cancel deletes nothing.
	safe->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(confirm->is_open());
	CHECK(db.list_types().size() == 1);

	view.open_delete_type_for_test(*business);
	view.confirm_delete_for_test();
	CHECK_FALSE(confirm->is_open());
	CHECK(db.list_types().empty());
	// Today's rule: the tasks stay, with no type.
	REQUIRE(db.find_task(kept).has_value());
	CHECK(db.find_task(kept)->type_id == 0);
	CHECK(toasts.said() == "Type deleted.");
	// Its row is gone (the closed popup keeps the question's words until the
	// next one).
	CHECK(view.findById("tasks-settings-type-" + std::to_string(*business)) == nullptr);
}

TEST_CASE("the change log: collapsed, counted, captioned, in words, with a name and the reader's time")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-log"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     admin = users.create_user("admin", "Avery Admin", auth::role::admin, auth::actor::system());
	REQUIRE(admin.has_value());

	auto next          = db.settings();
	next.allow_abandon = false;
	REQUIRE(db.update_settings(next, admin->user_id) == 1);
	const auto events = db.settings_events();
	REQUIRE(events.size() == 1);

	CHECK(tasks::setting_label("allow_member_move_columns") == "Members may move tasks between columns");
	CHECK(tasks::setting_label("allow_self_assign_unassigned") == "Members may take an unassigned task");
	CHECK(tasks::setting_label("allow_self_assign_assigned") == "Members may join an assigned task");
	CHECK(tasks::setting_label("allow_abandon") == "Members may remove themselves from a task");
	CHECK(tasks::setting_label("allow_member_edit_details") == "Members may edit task details");
	CHECK(tasks::setting_label("something_new") == "something_new");
	CHECK(tasks::setting_value_label("1") == "Allowed");
	CHECK(tasks::setting_value_label("0") == "Not allowed");
	CHECK(tasks::setting_change_text(events.front()) ==
	      "Members may remove themselves from a task: Allowed → Not allowed");

	const tasks::settings_view::actor_lookup lookup = [&users](long long id) -> std::optional<std::string> {
		const auto found = users.find_user_by_id(id);
		return found ? std::optional<std::string>{found->display_name} : std::nullopt;
	};

	for(const auto formats: {display::date_format{display::date_order::month_first, false},
	                         display::date_format{display::date_order::day_first, true}})
	{
		tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1, lookup, formats};
		const auto           html = render(view);
		CHECK(html.find("<details") != std::string::npos);
		CHECK(html.find("open=\"open\"") == std::string::npos);
		CHECK(html.find("Change log (1)") != std::string::npos);
		CHECK(html.find("Changes to these settings, newest first") != std::string::npos);
		CHECK(html.find("Avery Admin") != std::string::npos);
		CHECK(html.find("Members may remove themselves from a task: ") != std::string::npos);
		CHECK(html.find("Allowed → Not allowed") != std::string::npos);
		const auto when =
		  tasks::activity_time(events.front().occurred_at, formats, nullptr, tasks::current_year(nullptr));
		CAPTURE(when);
		CHECK(html.find(when) != std::string::npos);
	}
}

TEST_CASE("an empty change log still says how many, and that there are none")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-log-empty"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	const auto           html = render(view);
	CHECK(html.find("Change log (0)") != std::string::npos);
	CHECK(html.find("No changes yet.") != std::string::npos);
}

TEST_CASE("saving permissions announces it and adds to the change log")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"settings-save-log"};
	tasks::task_db              db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	view.set_toggle_for_test("allow_member_edit_details", false);
	view.save_for_test();
	CHECK(toasts.said() == "Permissions saved.");
	const auto html = render(view);
	CHECK(html.find("Change log (1)") != std::string::npos);
	CHECK(html.find("Members may edit task details: ") != std::string::npos);

	view.save_for_test();
	CHECK(toasts.said() == "Nothing changed.");
}

TEST_CASE("nothing on the screen, its popup or its pages says colour")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-spelling"};
	tasks::task_db db{file.path()};
	const auto     mech = db.create_type("Mechanical", "#5b7fd6");
	REQUIRE(mech.has_value());

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	view.open_add_type_for_test();
	view.type_form_for_test()->type_hex_for_test("bad");
	view.type_form_for_test()->save_for_test();
	CHECK(lower(render(view)).find("colour") == std::string::npos);

	tasks::type_page page{db, fixed_actor(auth::capabilities_for(auth::role::coach)), *mech};
	CHECK(lower(render(page)).find("colour") == std::string::npos);
	for(const auto error: {tasks::task_type_error::invalid_color, tasks::task_type_error::invalid_name,
	                       tasks::task_type_error::duplicate_name, tasks::task_type_error::not_found})
	{
		CHECK(lower(tasks::type_error_text(error)).find("colour") == std::string::npos);
	}
}

TEST_CASE("the add and edit page: saves, then goes back to the settings")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	temp_db        file{"settings-type-page"};
	tasks::task_db db{file.path()};

	{
		tasks::type_page page{db, fixed_actor(auth::capabilities_for(auth::role::coach)), std::nullopt};
		CHECK(anchor_to(page, "/tasks/settings") != nullptr);
		CHECK(has(button_texts(page), "Add type"));
		page.form_for_test()->set_name_for_test("Electrical");
		page.form_for_test()->type_hex_for_test("#d68a1f");
		page.form_for_test()->save_for_test();
		REQUIRE(db.list_types().size() == 1);
		CHECK(db.list_types().front().color == "#d68a1f");
	}

	const auto id = db.list_types().front().id;
	{
		tasks::type_page page{db, fixed_actor(auth::capabilities_for(auth::role::coach)), id};
		CHECK(has(button_texts(page), "Save type"));
		CHECK(page.form_for_test()->name() == "Electrical");
		// Without JavaScript the picker alone was changed: it wins.
		page.form_for_test()->pick_color_for_test("#112233");
		page.form_for_test()->set_name_for_test("Wiring");
		page.form_for_test()->save_for_test();
		CHECK(db.list_types().front().name == "Wiring");
		CHECK(db.list_types().front().color == "#112233");
	}
	{
		tasks::type_page page{db, fixed_actor(auth::capabilities_for(auth::role::coach)), id};
		page.form_for_test()->set_name_for_test("");
		page.form_for_test()->save_for_test();
		CHECK(page.form_for_test()->name_error_for_test() == "Enter a name.");
		CHECK_FALSE(page.summary_for_test().empty());
		CHECK(db.list_types().front().name == "Wiring");
	}
}

TEST_CASE("the delete page names the count and deletes only on Delete type")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	temp_db        file{"settings-delete-page"};
	tasks::task_db db{file.path()};
	const auto     mech = db.create_type("Mechanical", "#5b7fd6");
	REQUIRE(mech.has_value());
	const auto task_id = add_task(db, "Gearbox", *mech);

	tasks::delete_type_page page{db, fixed_actor(auth::capabilities_for(auth::role::coach)), *mech};
	const auto              html = render(page);
	CHECK(html.find("“Mechanical”") != std::string::npos);
	CHECK(html.find("1 task") != std::string::npos);
	CHECK(has(button_texts(page), "Delete type"));
	// The popup's question and buttons, in place, with its ids.
	CHECK(html.find("Delete this type?") != std::string::npos);
	CHECK(page.findById("type-delete-safe") != nullptr);
	CHECK(page.findById("type-delete-action") != nullptr);
	CHECK(db.list_types().size() == 1);

	page.confirm_for_test();
	CHECK(db.list_types().empty());
	CHECK(db.find_task(task_id)->type_id == 0);
}

TEST_CASE("every type write is refused once the viewer may no longer manage the board")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-revoked"};
	tasks::task_db db{file.path()};
	const auto     mech = db.create_type("Mechanical", "#5b7fd6");
	REQUIRE(mech.has_value());

	// A student's capabilities: the screen is never routed to one, but a
	// press is judged on what the viewer holds, not on how they got here.
	const auto student = auth::capabilities_for(auth::role::student);

	tasks::settings_view view{db, fixed_actor(student), 1};
	view.open_edit_type_for_test(*mech);
	if(view.type_form_for_test() != nullptr)
	{
		view.type_form_for_test()->set_name_for_test("Hijacked");
		view.type_form_for_test()->save_for_test();
	}
	view.open_delete_type_for_test(*mech);
	view.confirm_delete_for_test();
	REQUIRE(db.list_types().size() == 1);
	CHECK(db.list_types().front().name == "Mechanical");

	tasks::delete_type_page page{db, fixed_actor(student), *mech};
	page.confirm_for_test();
	CHECK(db.list_types().size() == 1);
}

TEST_CASE("saving board settings after the sign-in ended writes nothing and touches no widget")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	test_support::toast_capture toasts;
	temp_db                     file{"settings-signed-out"};
	tasks::task_db              db{file.path()};

	tasks::settings_view view{db, signed_out_actor(), 4};

	view.set_toggle_for_test("allow_abandon", false);
	view.save_for_test();

	CHECK(db.settings().allow_abandon);
	CHECK(db.settings_events().empty());
	CHECK(toasts.said().empty());
	CHECK(view.summary_for_test().empty());
}

TEST_CASE("Save permissions applies only the boxes this screen changed, never a stale one")
{
	// Coach A's screen showed every box ticked. Coach B, in another browser,
	// then turned off "move between columns". A ticks nothing new there and
	// turns off "edit details". A's post still carries the stale ticked move
	// box, which used to turn B's restriction back on, logged as A's change.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-stale-screen"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};

	tasks::settings_entry coach_b     = db.settings();
	coach_b.allow_member_move_columns = false;
	REQUIRE(db.update_settings(coach_b, /*actor_id=*/2).has_value());

	view.set_toggle_for_test("allow_member_edit_details", false);
	view.save_for_test();

	const auto stored = db.settings();
	CHECK_FALSE(stored.allow_member_move_columns);
	CHECK_FALSE(stored.allow_member_edit_details);
	// Only A's own change is logged under A.
	const auto events = db.settings_events();
	CHECK(std::ranges::count_if(events, [](const auto& e) { return e.actor_id == 1; }) == 1);
	// And the screen now shows what is stored, B's change included.
	CHECK_FALSE(view.toggle_checked("allow_member_move_columns"));
}

// ── The attachment limit ───────────────────────────────────────────────────

TEST_CASE("Board settings shows 'Largest task attachment (MB)' at 40, with the server's ceiling")
{
	Wt::Test::WTestEnvironment        env;
	Wt::WApplication                  app{env};
	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(media::template_max_request_kb * 1024LL);

	temp_db        file{"settings-attachment-limit-render"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};
	CHECK(view.attachment_limit_for_test() == "40");
	const auto html = render(view);
	CHECK(html.find("Largest task attachment (MB)") != std::string::npos);
	CHECK(html.find("From 1 to 48 MB, this server's limit.") != std::string::npos);
	CHECK(has(button_texts(view), "Save limit"));
}

TEST_CASE("the attachment limit saves 1 to the ceiling and refuses 0 and the ceiling + 1")
{
	Wt::Test::WTestEnvironment        env;
	Wt::WApplication                  app{env};
	test_support::toast_capture       toasts;
	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(media::template_max_request_kb * 1024LL);
	REQUIRE(tasks::attachment_ceiling_mb() == 48);

	temp_db        file{"settings-attachment-limit-save"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};

	view.set_attachment_limit_for_test("1");
	view.save_attachment_limit_for_test();
	CHECK(db.settings().max_attachment_mb == 1);
	CHECK(toasts.said() == "Attachment limit saved.");

	view.set_attachment_limit_for_test("48");
	view.save_attachment_limit_for_test();
	CHECK(db.settings().max_attachment_mb == 48);
	CHECK(view.attachment_limit_error_for_test().empty());

	for(const auto* refused: {"0", "49", "", "ten", "2.5"})
	{
		view.set_attachment_limit_for_test(refused);
		view.save_attachment_limit_for_test();
		CHECK(db.settings().max_attachment_mb == 48);
		CHECK(view.attachment_limit_error_for_test() == "Enter a whole number of MB from 1 to 48.");
	}

	// In the change log, in words, and the permissions untouched by it.
	const auto html = render(view);
	CHECK(html.find("Largest task attachment (MB): ") != std::string::npos);
	CHECK(html.find("40 → 1") != std::string::npos);
	CHECK(db.settings().allow_member_move_columns);
}

TEST_CASE("Save permissions leaves the attachment limit as it is stored")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"settings-attachment-limit-permissions"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};

	// Another coach changed it after this screen was drawn.
	auto other              = db.settings();
	other.max_attachment_mb = 12;
	REQUIRE(db.update_settings(other, 2).has_value());

	view.set_toggle_for_test("allow_abandon", false);
	view.save_for_test();
	CHECK(db.settings().max_attachment_mb == 12);
	CHECK_FALSE(db.settings().allow_abandon);
}

TEST_CASE("a Save limit does not let a later Save permissions revert another coach's box")
{
	// Each card's save refreshes only its own part of the baseline: the limit
	// card must not take in a box the permissions card still shows as it was.
	Wt::Test::WTestEnvironment        env;
	Wt::WApplication                  app{env};
	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(media::template_max_request_kb * 1024LL);

	temp_db        file{"settings-limit-then-permissions"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};

	auto other          = db.settings();
	other.allow_abandon = false;
	REQUIRE(db.update_settings(other, 2).has_value());

	view.set_attachment_limit_for_test("12");
	view.save_attachment_limit_for_test();
	REQUIRE(db.settings().max_attachment_mb == 12);

	view.set_toggle_for_test("allow_member_edit_details", false);
	view.save_for_test();

	const auto stored = db.settings();
	CHECK_FALSE(stored.allow_member_edit_details);
	CHECK_FALSE(stored.allow_abandon);
	CHECK(stored.max_attachment_mb == 12);
}

TEST_CASE("a Save permissions does not let a later Save limit revert another coach's limit")
{
	Wt::Test::WTestEnvironment        env;
	Wt::WApplication                  app{env};
	test_support::request_limit_guard limit_guard;
	media::set_max_request_bytes(media::template_max_request_kb * 1024LL);

	temp_db        file{"settings-permissions-then-limit"};
	tasks::task_db db{file.path()};

	tasks::settings_view view{db, fixed_actor(auth::capabilities_for(auth::role::coach)), 1};

	auto other              = db.settings();
	other.max_attachment_mb = 20;
	REQUIRE(db.update_settings(other, 2).has_value());

	view.set_toggle_for_test("allow_member_edit_details", false);
	view.save_for_test();
	REQUIRE_FALSE(db.settings().allow_member_edit_details);

	// The limit field untouched, as a no-JavaScript Save limit posts it.
	view.save_attachment_limit_for_test();
	CHECK(db.settings().max_attachment_mb == 20);
	CHECK_FALSE(db.settings().allow_member_edit_details);
}
