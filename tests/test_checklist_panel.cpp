// test_checklist_panel — a task's checklists on the task page: drawing, ticking,
// adding (and pasting), editing, deleting and moving items, each written at once,
// and the refusals (spec 2026-12-17-checklists-copy-search-design.md, Part 1).
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "auth/display_name.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/checklist_panel.hpp"
#include "tasks/task_editor.hpp"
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

	bool contains(const std::string& haystack, const std::string& needle)
	{
		return haystack.find(needle) != std::string::npos;
	}

	auth::capability_set coach_caps()
	{
		return auth::capabilities_for(auth::role::coach);
	}

	// A task with the checklist "Shopping" holding `items`.
	struct seeded
	{
		temp_db                file;
		tasks::task_db         db;
		auth::user_db          users;
		long long              task{0};
		long long              checklist{0};
		std::vector<long long> items;

		seeded(const std::string& stem, const std::vector<std::string>& texts):
		  file{stem}, db{file.path()}, users{file.path()}
		{
			task      = db.create_task(minimal_task("Pack for the event"), 1);
			checklist = db.add_checklist(task, "Shopping", 1).value();
			if(!texts.empty())
			{
				items = db.add_items(checklist, texts).value();
			}
		}

		std::vector<std::string> texts()
		{
			std::vector<std::string> out;
			for(const auto& c: db.checklists_for(task))
			{
				for(const auto& i: c.items)
				{
					out.push_back(i.text);
				}
			}
			return out;
		}

		tasks::checklist_item_entry item(long long id)
		{
			for(const auto& c: db.checklists_for(task))
			{
				for(const auto& i: c.items)
				{
					if(i.id == id)
					{
						return i;
					}
				}
			}
			FAIL("no such item");
			return {};
		}

		tasks::checklist_panel* panel(Wt::WApplication& app, auth::capability_set caps, long long viewer = 1)
		{
			return app.root()->addNew<tasks::checklist_panel>(
			  db, task, tasks::permissions_for(caps, db.settings()),
			  tasks::checklist_panel_deps{.users = users, .check = fixed_actor(caps), .viewer_id = viewer});
		}
	};

	std::string text_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const text = find_by_id<Wt::WText>(root, id);
		return text == nullptr ? std::string{} : text->text().toUTF8();
	}

	std::string id_of(const std::string& prefix, long long id, const std::string& suffix = {})
	{
		return prefix + std::to_string(id) + suffix;
	}
} // namespace

TEST_CASE("the panel draws each checklist with its count and items", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-draw", {"a", "b", "c"}};

	const auto sam = fx.users.create_user("sam", "Sam Okafor", auth::role::mentor, auth::actor::system());
	REQUIRE(sam.has_value());
	REQUIRE(fx.db.set_ticked(fx.items[0], true, sam->user_id).has_value());
	REQUIRE(fx.db.set_ticked(fx.items[2], true, 9999).has_value()); // an account since removed

	auto* const panel = fx.panel(app, coach_caps());
	const auto  html  = render(*panel);
	CHECK(contains(html, R"(id="task-checklists-heading")"));
	CHECK(contains(html, ">Checklists<"));
	CHECK(contains(html, R"(id="task-checklists-summary")"));
	CHECK(contains(html, "data-dirty-ignore"));
	CHECK(contains(html, id_of(R"(id="checklist-)", fx.checklist, R"(-heading")")));
	CHECK(contains(html, ">Shopping<"));
	CHECK(contains(html, "2 of 3"));
	CHECK(contains(html, id_of(R"(id="checklist-item-)", fx.items[0], R"(-box")")));
	CHECK(contains(html, id_of(R"(aria-describedby="checklist-item-)", fx.items[0], R"(-by")")));
	CHECK(contains(html, id_of(R"(id="checklist-)", fx.checklist, R"(-new")")));
	CHECK(contains(html, id_of(R"(id="checklist-)", fx.checklist, R"(-add")")));

	auto* const by = find_by_id<Wt::WText>(*panel, id_of("checklist-item-", fx.items[0], "-by"));
	REQUIRE(by != nullptr);
	CHECK(contains(by->text().toUTF8(), "Sam Okafor · "));
	auto* const removed = find_by_id<Wt::WText>(*panel, id_of("checklist-item-", fx.items[2], "-by"));
	REQUIRE(removed != nullptr);
	CHECK(contains(removed->text().toUTF8(), std::string{auth::removed_member_name} + " · "));
	auto* const unticked = find_by_id<Wt::WText>(*panel, id_of("checklist-item-", fx.items[1], "-by"));
	REQUIRE(unticked != nullptr);
	CHECK(unticked->text().empty());

	// The first row has no Move up, the last no Move down.
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[0], "-up")) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[0], "-down")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[2], "-up")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[2], "-down")) == nullptr);
}

TEST_CASE("ticking writes at once, sets the count in place and leaves the task form clean", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-tick", {"a", "b"}};
	REQUIRE(fx.db.set_ticked(fx.items[0], true, 1).has_value());
	const auto version = fx.db.find_task(fx.task)->version;

	tasks::task_editor editor{fx.db,
	                          fx.task,
	                          tasks::permissions_for(coach_caps(), fx.db.settings()),
	                          coach_caps(),
	                          fixed_actor(coach_caps()),
	                          1,
	                          fx.users};
	auto* const        panel = find_by_id<tasks::checklist_panel>(editor, "task-checklists");
	REQUIRE(panel != nullptr);
	int settled = 0;
	editor.settled().connect([&] { ++settled; });

	panel->tick_for_test(fx.items[1], true);
	CHECK(fx.item(fx.items[1]).checked);
	CHECK(fx.item(fx.items[1]).checked_by == 1);
	auto* const count = find_by_id<Wt::WText>(editor, id_of("checklist-", fx.checklist, "-count"));
	REQUIRE(count != nullptr);
	CHECK(count->text().toUTF8() == "2 of 2");
	CHECK(fx.db.find_task(fx.task)->version == version);
	CHECK_FALSE(editor.has_unsaved_work());
	CHECK(toasts.said().empty());
	CHECK(settled == 1);

	panel->tick_for_test(fx.items[0], false);
	CHECK_FALSE(fx.item(fx.items[0]).checked);
	CHECK(find_by_id<Wt::WText>(editor, id_of("checklist-", fx.checklist, "-count"))->text().toUTF8() == "1 of 2");
	CHECK(find_by_id<Wt::WText>(editor, id_of("checklist-item-", fx.items[0], "-by"))->text().empty());
}

TEST_CASE("Enter's Add adds the item and keeps the field for the next", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-add", {"a"}};
	auto* const                 panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "Spare bolts");
	CHECK(panel->has_draft());
	panel->add_item_for_test(fx.checklist);
	CHECK(fx.texts() == std::vector<std::string>{"a", "Spare bolts"});
	CHECK(panel->new_item_text_for_test(fx.checklist).empty());
	CHECK_FALSE(panel->has_draft());
	CHECK(toasts.said() == "Added.");
	CHECK(panel->focus_target_for_test() == id_of("checklist-", fx.checklist, "-new"));
	CHECK(contains(render(*panel), ">Spare bolts<"));
}

TEST_CASE("a paste adds one item per line", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-paste", {}};
	auto* const                 panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "a\n\nb\r\nc");
	panel->add_item_for_test(fx.checklist);
	CHECK(fx.texts() == std::vector<std::string>{"a", "b", "c"});
	CHECK(toasts.said() == "Added 3 items.");
}

TEST_CASE("a paste past the limit adds nothing and keeps the text", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	std::vector<std::string>    many;
	for(int i = 0; i < 199; ++i)
	{
		many.push_back("item " + std::to_string(i));
	}
	seeded      fx{"checklist-panel-limit", many};
	auto* const panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "x\ny");
	panel->add_item_for_test(fx.checklist);
	CHECK(panel->summary_text() == "A checklist can have at most 200 items; this one has room for 1 more.");
	CHECK(fx.texts().size() == 199);
	CHECK(panel->new_item_text_for_test(fx.checklist) == "x\ny");
	CHECK(toasts.said().empty());

	panel->type_new_item_for_test(fx.checklist, "ok\n" + std::string(201, 'x'));
	panel->add_item_for_test(fx.checklist);
	CHECK(panel->summary_text() == "Line 2: An item can be at most 200 characters.");
	CHECK(fx.texts().size() == 199);
	CHECK(panel->new_item_text_for_test(fx.checklist) == "ok\n" + std::string(201, 'x'));
}

TEST_CASE("an edit saves in place", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-edit", {"Zip ties", "Bolts"}};
	REQUIRE(fx.db.set_ticked(fx.items[0], true, 1).has_value());
	auto* const panel = fx.panel(app, coach_caps());

	panel->open_edit_for_test(fx.items[0]);
	CHECK(find_by_id<Wt::WFormWidget>(*panel, id_of("checklist-item-", fx.items[0], "-field")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[0], "-save")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[0], "-cancel")) != nullptr);
	CHECK_FALSE(panel->has_draft());
	panel->type_edit_for_test(fx.items[0], "Zip ties (100)");
	CHECK(panel->has_draft());
	panel->save_edit_for_test(fx.items[0]);

	CHECK(fx.item(fx.items[0]).text == "Zip ties (100)");
	CHECK(fx.item(fx.items[0]).checked);
	CHECK(find_by_id<Wt::WFormWidget>(*panel, id_of("checklist-item-", fx.items[0], "-field")) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[0], "-edit")) != nullptr);
	CHECK_FALSE(panel->has_draft());
	CHECK(toasts.said() == "Saved.");
	CHECK(panel->focus_target_for_test() == id_of("checklist-item-", fx.items[0], "-edit"));
}

TEST_CASE("an edit saved after another tab deleted the item is refused and keeps the typing", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-edit-stale", {"Zip ties", "Bolts"}};
	auto* const                panel = fx.panel(app, coach_caps());

	panel->open_edit_for_test(fx.items[0]);
	panel->type_edit_for_test(fx.items[0], "Zip ties (100)");
	REQUIRE(fx.db.delete_item(fx.items[0], "Zip ties").has_value());
	panel->save_edit_for_test(fx.items[0]);

	CHECK(panel->summary_text() == "This checklist changed since it was shown.");
	CHECK(fx.texts() == std::vector<std::string>{"Bolts"});
	CHECK(find_by_id<Wt::WWidget>(*panel, id_of("checklist-item-", fx.items[0])) == nullptr);
	CHECK(panel->new_item_text_for_test(fx.checklist) == "Zip ties (100)");
	CHECK(text_of(*panel, "task-checklists-summary-note") == "Your words were put in Add an item.");
	CHECK(panel->has_draft());
}

TEST_CASE("an edit whose item went keeps the add field's own text and puts the words after it",
          "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-edit-stale-add", {"Zip ties", "Bolts"}};
	auto* const                panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "Spare nuts");
	panel->open_edit_for_test(fx.items[0]);
	panel->type_edit_for_test(fx.items[0], "Zip ties (100)");
	REQUIRE(fx.db.delete_item(fx.items[0], "Zip ties").has_value());
	panel->save_edit_for_test(fx.items[0]);

	CHECK(panel->summary_text() == "This checklist changed since it was shown.");
	CHECK(panel->new_item_text_for_test(fx.checklist) == "Spare nuts\nZip ties (100)");
	CHECK(text_of(*panel, "task-checklists-summary-note") ==
	      "Your words were added at the end of Add an item, after what was there.");
}

TEST_CASE("an open edit is not taken over by another tab's change through a later redraw", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-edit-redraw", {"Zip ties", "Bolts"}};
	auto* const                panel = fx.panel(app, coach_caps());

	panel->open_edit_for_test(fx.items[0]);
	panel->type_edit_for_test(fx.items[0], "Mine");
	REQUIRE(fx.db.edit_item(fx.items[0], "Zip ties", "Theirs").has_value());
	// Any other redraw of the checklist (an item added here) must not adopt "Theirs".
	panel->type_new_item_for_test(fx.checklist, "Spare bolts");
	panel->add_item_for_test(fx.checklist);
	REQUIRE(fx.texts().size() == 3);
	panel->save_edit_for_test(fx.items[0]);

	CHECK(panel->summary_text() == "This checklist changed since it was shown.");
	CHECK(fx.item(fx.items[0]).text == "Theirs");
}

TEST_CASE("a second Edit keeps the first open while it holds typing", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-edit-one", {"Zip ties", "Bolts"}};
	auto* const                panel = fx.panel(app, coach_caps());

	panel->open_edit_for_test(fx.items[0]);
	panel->type_edit_for_test(fx.items[0], "Zip ties (100)");
	panel->open_edit_for_test(fx.items[1]);
	auto* const first = find_by_id<Wt::WFormWidget>(*panel, id_of("checklist-item-", fx.items[0], "-field"));
	REQUIRE(first != nullptr);
	CHECK(first->valueText().toUTF8() == "Zip ties (100)");
	CHECK(find_by_id<Wt::WFormWidget>(*panel, id_of("checklist-item-", fx.items[1], "-field")) == nullptr);
	CHECK(panel->focus_target_for_test() == id_of("checklist-item-", fx.items[0], "-field"));

	// With nothing typed, a second Edit moves the edit.
	panel->type_edit_for_test(fx.items[0], "Zip ties");
	panel->open_edit_for_test(fx.items[1]);
	CHECK(find_by_id<Wt::WFormWidget>(*panel, id_of("checklist-item-", fx.items[0], "-field")) == nullptr);
	CHECK(find_by_id<Wt::WFormWidget>(*panel, id_of("checklist-item-", fx.items[1], "-field")) != nullptr);
}

TEST_CASE("Edit or Cancel on an item another tab deleted puts the focus on what is there", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-gone-focus", {"Zip ties", "Bolts"}};
	auto* const                panel = fx.panel(app, coach_caps());

	REQUIRE(fx.db.delete_item(fx.items[0], "Zip ties").has_value());
	panel->open_edit_for_test(fx.items[0]);
	CHECK(panel->summary_text() == "This checklist changed since it was shown.");
	CHECK(find_by_id<Wt::WWidget>(*panel, panel->focus_target_for_test()) != nullptr);
	CHECK(panel->focus_target_for_test() == id_of("checklist-", fx.checklist, "-new"));

	panel->open_edit_for_test(fx.items[1]);
	REQUIRE(fx.db.delete_item(fx.items[1], "Bolts").has_value());
	click(*panel, id_of("checklist-item-", fx.items[1], "-cancel"));
	CHECK(find_by_id<Wt::WWidget>(*panel, panel->focus_target_for_test()) != nullptr);
	CHECK(panel->focus_target_for_test() == id_of("checklist-", fx.checklist, "-new"));
}

TEST_CASE("Add with a blank field does nothing", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-blank-add", {"a"}};
	auto* const                panel   = fx.panel(app, coach_caps());
	int                        settled = 0;
	panel->settled().connect([&] { ++settled; });

	panel->type_new_item_for_test(fx.checklist, "  \n ");
	panel->add_item_for_test(fx.checklist);
	CHECK(panel->summary_text().empty());
	CHECK(panel->focus_target_for_test().empty());
	CHECK(fx.texts() == std::vector<std::string>{"a"});
	CHECK(settled == 0);
}

TEST_CASE("an edit saved after another tab changed the item is refused and reopened over it", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-edit-changed", {"Zip ties"}};
	auto* const                panel = fx.panel(app, coach_caps());

	panel->open_edit_for_test(fx.items[0]);
	panel->type_edit_for_test(fx.items[0], "Mine");
	REQUIRE(fx.db.edit_item(fx.items[0], "Zip ties", "Theirs").has_value());
	panel->save_edit_for_test(fx.items[0]);
	CHECK(panel->summary_text() == "This checklist changed since it was shown.");
	auto* const field = find_by_id<Wt::WFormWidget>(*panel, id_of("checklist-item-", fx.items[0], "-field"));
	REQUIRE(field != nullptr);
	CHECK(field->valueText().toUTF8() == "Mine");
	CHECK(fx.item(fx.items[0]).text == "Theirs");

	// Saved again, over what is stored now.
	panel->save_edit_for_test(fx.items[0]);
	CHECK(fx.item(fx.items[0]).text == "Mine");
}

TEST_CASE("delete needs no question and moves the focus to the next item", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-delete", {"a", "b", "c"}};
	auto* const                 panel = fx.panel(app, coach_caps());

	panel->delete_item_for_test(fx.items[1]);
	CHECK(fx.texts() == std::vector<std::string>{"a", "c"});
	CHECK(find_by_id<Wt::WWidget>(*panel, id_of("checklist-item-", fx.items[1])) == nullptr);
	CHECK(toasts.said() == "Deleted “b”.");
	CHECK(panel->focus_target_for_test() == id_of("checklist-item-", fx.items[2], "-box"));
}

TEST_CASE("Move up and Move down reorder within the checklist", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-move", {"a", "b", "c"}};
	auto* const                 panel = fx.panel(app, coach_caps());

	panel->move_item_for_test(fx.items[0], +1);
	CHECK(fx.texts() == std::vector<std::string>{"b", "a", "c"});
	CHECK(toasts.said() == "Moved “a” to position 2 of 3.");
	panel->move_item_for_test(fx.items[2], -1);
	CHECK(fx.texts() == std::vector<std::string>{"b", "c", "a"});
	CHECK(toasts.said() == "Moved “c” to position 2 of 3.");
	// Now first: Move up is gone, so the focus goes to Move down.
	panel->move_item_for_test(fx.items[2], -1);
	CHECK(fx.texts() == std::vector<std::string>{"c", "b", "a"});
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[2], "-up")) == nullptr);
	CHECK(panel->focus_target_for_test() == id_of("checklist-item-", fx.items[2], "-down"));
}

TEST_CASE("a press after edit_details was taken away is refused and redraws read-only", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-revoked", {"a"}};
	const auto                 student = auth::capabilities_for(auth::role::student);
	auto* const                panel   = fx.panel(app, student, 2);
	REQUIRE(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-", fx.checklist, "-add")) != nullptr);

	auto settings                      = fx.db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(fx.db.update_settings(settings, 1).has_value());

	panel->tick_for_test(fx.items[0], true);
	CHECK(panel->summary_text() == "You are no longer permitted to edit this task's details.");
	CHECK_FALSE(fx.item(fx.items[0]).checked);
	auto* const box = find_by_id<Wt::WCheckBox>(*panel, id_of("checklist-item-", fx.items[0], "-box"));
	REQUIRE(box != nullptr);
	CHECK_FALSE(box->isEnabled());
	CHECK_FALSE(box->isChecked());
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-", fx.checklist, "-add")) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[0], "-edit")) == nullptr);
}

TEST_CASE("a press after the sign-in ended does nothing", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-signed-out", {"a"}};
	auto* const                panel = app.root()->addNew<tasks::checklist_panel>(
    fx.db, fx.task, tasks::permissions_for(coach_caps(), fx.db.settings()),
    tasks::checklist_panel_deps{.users = fx.users, .check = signed_out_actor(), .viewer_id = 1});
	int settled = 0;
	panel->settled().connect([&] { ++settled; });

	panel->tick_for_test(fx.items[0], true);
	CHECK_FALSE(fx.item(fx.items[0]).checked);
	CHECK(settled == 0);
}

TEST_CASE("an archived task's checklists are drawn read-only", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-archived", {"a"}};
	REQUIRE(fx.db.archive_task(fx.task, fx.db.find_task(fx.task)->version, 1).has_value());
	auto* const panel = fx.panel(app, coach_caps());

	const auto html = render(*panel);
	CHECK(contains(html, R"(id="task-checklists-heading")"));
	CHECK(contains(html, ">a<"));
	auto* const box = find_by_id<Wt::WCheckBox>(*panel, id_of("checklist-item-", fx.items[0], "-box"));
	REQUIRE(box != nullptr);
	CHECK_FALSE(box->isEnabled());
	CHECK(find_by_id<Wt::WWidget>(*panel, id_of("checklist-", fx.checklist, "-new")) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[0], "-delete")) == nullptr);
}

TEST_CASE("a review task draws no checklists", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"checklist-panel-review"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const auto review = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 1, {1});
	REQUIRE(review.has_value());

	tasks::task_editor editor{
	  db, review->id, tasks::permissions_for(coach_caps(), db.settings()), coach_caps(), fixed_actor(coach_caps()),
	  1,  users};
	CHECK_FALSE(contains(render(editor), "task-checklists"));
}

TEST_CASE("typing in the add field is unsaved work for the quick look", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-draft", {"a"}};

	tasks::task_editor editor{fx.db,
	                          fx.task,
	                          tasks::permissions_for(coach_caps(), fx.db.settings()),
	                          coach_caps(),
	                          fixed_actor(coach_caps()),
	                          1,
	                          fx.users};
	auto* const        panel = find_by_id<tasks::checklist_panel>(editor, "task-checklists");
	REQUIRE(panel != nullptr);
	CHECK_FALSE(editor.has_unsaved_work());
	panel->type_new_item_for_test(fx.checklist, "Spare bolts");
	CHECK(panel->has_draft());
	CHECK(editor.has_unsaved_work());
	panel->type_new_item_for_test(fx.checklist, "   ");
	CHECK_FALSE(panel->has_draft());
}
