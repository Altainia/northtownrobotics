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
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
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

TEST_CASE("Enter's Add holds the item pending, unwritten, and keeps the field for the next", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-add", {"a"}};
	auto* const                 panel   = fx.panel(app, coach_caps());
	int                         changes = 0;
	panel->pending_changed().connect([&] { ++changes; });

	panel->type_new_item_for_test(fx.checklist, "Spare bolts");
	CHECK(panel->has_draft());
	panel->add_item_for_test(fx.checklist);
	// Not written: shown at the end of its checklist, marked as pending.
	CHECK(fx.texts() == std::vector<std::string>{"a"});
	CHECK(panel->pending_count() == 1);
	CHECK(panel->pending_by_checklist() ==
	      std::map<long long, std::vector<std::string>>{{fx.checklist, {"Spare bolts"}}});
	CHECK(changes == 1);
	CHECK(panel->new_item_text_for_test(fx.checklist).empty());
	CHECK_FALSE(panel->has_draft());
	CHECK(toasts.said() == "Added.");
	CHECK(text_of(*panel, "task-checklists-summary-note") == "Save changes to keep it.");
	CHECK(panel->focus_target_for_test() == id_of("checklist-", fx.checklist, "-new"));
	const auto html = render(*panel);
	CHECK(contains(html, R"(id="checklist-pending-1")"));
	CHECK(contains(html, ">Spare bolts<"));
	CHECK(contains(html, "checklist-item-pending"));
	CHECK(contains(html, ">Not saved<"));
	CHECK(contains(html, R"(id="checklist-pending-1-remove")"));
	// No box, no Edit, no moves; after the stored item.
	auto* const row = find_by_id<Wt::WContainerWidget>(*panel, "checklist-pending-1");
	REQUIRE(row != nullptr);
	const auto row_html = render(*row);
	CHECK_FALSE(contains(row_html, "checkbox"));
	CHECK_FALSE(contains(row_html, "-edit"));
	CHECK_FALSE(contains(row_html, "-up\""));
	CHECK_FALSE(contains(row_html, "data-checklist-item"));
	CHECK(html.find(id_of("checklist-item-", fx.items[0])) < html.find("checklist-pending-1"));
	CHECK(text_of(*panel, id_of("checklist-", fx.checklist, "-count")) == "0 of 1");

	// Written by the editor's Save (commit_pending), then drawn as stored.
	const auto version   = fx.db.find_task(fx.task)->version;
	const auto committed = panel->commit_pending();
	CHECK(committed.added == 1);
	CHECK(committed.refusals.empty());
	CHECK(fx.texts() == std::vector<std::string>{"a", "Spare bolts"});
	CHECK(fx.db.find_task(fx.task)->version == version);
	CHECK(panel->pending_count() == 0);
	CHECK(changes == 2);
	CHECK(find_by_id<Wt::WWidget>(*panel, "checklist-pending-1") == nullptr);
	CHECK(text_of(*panel, id_of("checklist-", fx.checklist, "-count")) == "0 of 2");
}

TEST_CASE("a paste holds one pending item per line, written together", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-paste", {}};
	auto* const                 panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "a\n\nb\r\nc");
	panel->add_item_for_test(fx.checklist);
	CHECK(fx.texts().empty());
	CHECK(panel->pending_count() == 3);
	CHECK(toasts.said() == "Added 3 items.");
	CHECK(text_of(*panel, "task-checklists-summary-note") == "Save changes to keep them.");
	CHECK(panel->commit_pending().added == 3);
	CHECK(fx.texts() == std::vector<std::string>{"a", "b", "c"});
}

TEST_CASE("Remove discards a pending item and puts the focus on what is left", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-remove", {"a"}};
	auto* const                 panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "one\ntwo");
	panel->add_item_for_test(fx.checklist);
	REQUIRE(panel->pending_count() == 2);
	panel->remove_pending_for_test(1);
	CHECK(panel->pending_by_checklist() == std::map<long long, std::vector<std::string>>{{fx.checklist, {"two"}}});
	CHECK(find_by_id<Wt::WWidget>(*panel, "checklist-pending-1") == nullptr);
	CHECK(panel->focus_target_for_test() == "checklist-pending-2-remove");
	CHECK(toasts.said() == "Removed.");
	click(*panel, "checklist-pending-2-remove");
	CHECK(panel->pending_count() == 0);
	CHECK(panel->focus_target_for_test() == id_of("checklist-", fx.checklist, "-new"));
	CHECK(fx.texts() == std::vector<std::string>{"a"});
}

TEST_CASE("the item limit counts the pending items with the stored ones", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	std::vector<std::string>    many;
	for(int i = 0; i < 198; ++i)
	{
		many.push_back("item " + std::to_string(i));
	}
	seeded      fx{"checklist-panel-pending-limit", many};
	auto* const panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "x");
	panel->add_item_for_test(fx.checklist);
	REQUIRE(panel->pending_count() == 1);
	panel->type_new_item_for_test(fx.checklist, "y\nz");
	panel->add_item_for_test(fx.checklist);
	CHECK(panel->summary_text() == "A checklist can have at most 200 items; this one has room for 1 more.");
	CHECK(panel->pending_count() == 1);
	CHECK(panel->new_item_text_for_test(fx.checklist) == "y\nz");

	// Checked again at Save: room taken elsewhere since keeps them pending.
	REQUIRE(fx.db.add_items(fx.checklist, {"theirs", "also theirs"}).has_value());
	const auto committed = panel->commit_pending();
	CHECK(committed.added == 0);
	CHECK(committed.refusals ==
	      std::vector<std::string>{"A checklist can have at most 200 items; this one is full."});
	CHECK(panel->pending_count() == 1);
	CHECK(find_by_id<Wt::WWidget>(*panel, "checklist-pending-1") != nullptr);
}

TEST_CASE("pending items whose checklist was deleted are refused at Save and kept", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-pending-gone", {"a"}};
	auto* const                panel = fx.panel(app, coach_caps());

	panel->type_new_item_for_test(fx.checklist, "Spare bolts");
	panel->add_item_for_test(fx.checklist);
	REQUIRE(fx.db.delete_checklist(fx.checklist, "Shopping", 1, 2).has_value());
	const auto committed = panel->commit_pending();
	CHECK(committed.added == 0);
	CHECK(committed.refusals ==
	      std::vector<std::string>{"These items weren't added: the checklist “Shopping” was deleted."});
	CHECK(panel->pending_count() == 1);
	CHECK(find_by_id<Wt::WWidget>(*panel, "checklist-pending-1") != nullptr);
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
	REQUIRE(panel->commit_pending().added == 1);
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
	REQUIRE(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-", fx.checklist, "-more")) != nullptr);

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
	CHECK(find_by_id<Wt::WPushButton>(*panel, "checklist-add-open") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-", fx.checklist, "-more")) == nullptr);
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
	CHECK(find_by_id<Wt::WPushButton>(*panel, "checklist-add-open") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-", fx.checklist, "-more")) == nullptr);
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

// ---- Checklists themselves (plan Task 4) ----

namespace
{
	// The task page's editor, built with the screen's confirmation popup.
	struct with_editor
	{
		ui::confirm_popup  popup{"task-confirm"};
		tasks::task_editor editor;

		explicit with_editor(seeded& fx, auth::capability_set caps = coach_caps()):
		  editor{fx.db,
		         fx.task,
		         tasks::permissions_for(caps, fx.db.settings()),
		         caps,
		         fixed_actor(caps),
		         1,
		         fx.users,
		         {},
		         {},
		         {},
		         nullptr,
		         tasks::editor_host::page,
		         {},
		         &popup}
		{
		}

		tasks::checklist_panel& panel()
		{
			auto* const found = find_by_id<tasks::checklist_panel>(editor, "task-checklists");
			REQUIRE(found != nullptr);
			return *found;
		}

		std::string activity() { return render(*editor.activity_host()); }
	};

	std::vector<std::string> names_of(tasks::task_db& db, long long task)
	{
		std::vector<std::string> out;
		for(const auto& c: db.checklists_for(task))
		{
			out.push_back(c.name);
		}
		return out;
	}

	std::string field_error(Wt::WWidget& root, const std::string& field_id)
	{
		return text_of(root, field_id + "-error");
	}

	std::string field_value(Wt::WWidget& root, const std::string& field_id)
	{
		auto* const field = find_by_id<Wt::WFormWidget>(root, field_id);
		return field == nullptr ? std::string{"(no field)"} : field->valueText().toUTF8();
	}
} // namespace

TEST_CASE("Add checklist asks for a name and adds it last, with an Activity item", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-add-checklist", {"a"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	REQUIRE(find_by_id<Wt::WPushButton>(panel, "checklist-add-open") != nullptr);
	CHECK(find_by_id<Wt::WFormWidget>(panel, "checklist-add-name") == nullptr);
	panel.open_add_checklist_for_test();
	CHECK(find_by_id<Wt::WFormWidget>(panel, "checklist-add-name") != nullptr);
	CHECK(contains(render(panel), R"(for="checklist-add-name")"));
	CHECK(contains(render(panel), ">Checklist name<"));
	CHECK(find_by_id<Wt::WPushButton>(panel, "checklist-add-cancel") != nullptr);
	CHECK(panel.focus_target_for_test() == "checklist-add-name");

	panel.type_checklist_name_for_test("Spares");
	CHECK(panel.has_draft());
	panel.add_checklist_for_test();

	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Shopping", "Spares"});
	const auto added = fx.db.checklists_for(fx.task).back().id;
	CHECK(contains(page.activity(), "added the checklist Spares"));
	CHECK(panel.focus_target_for_test() == id_of("checklist-", added, "-new"));
	CHECK(toasts.said() == "Added the checklist “Spares”.");
	CHECK(find_by_id<Wt::WFormWidget>(panel, "checklist-add-name") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(panel, "checklist-add-open") != nullptr);
	CHECK_FALSE(panel.has_draft());
}

TEST_CASE("a blank or too long name is refused on the field and keeps the typing", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-add-checklist-refused", {}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	panel.open_add_checklist_for_test();
	panel.type_checklist_name_for_test("   ");
	panel.add_checklist_for_test();
	CHECK(panel.summary_text() == "Enter a name for the checklist.");
	CHECK(field_error(panel, "checklist-add-name") == "Enter a name for the checklist.");
	CHECK(names_of(fx.db, fx.task).size() == 1);

	const std::string long_name(81, 'n');
	panel.type_checklist_name_for_test(long_name);
	panel.add_checklist_for_test();
	CHECK(panel.summary_text() == "A checklist's name can be at most 80 characters.");
	CHECK(field_error(panel, "checklist-add-name") == "A checklist's name can be at most 80 characters.");
	CHECK(field_value(panel, "checklist-add-name") == long_name);
	CHECK(names_of(fx.db, fx.task).size() == 1);
}

TEST_CASE("the 21st checklist is refused", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-add-checklist-limit", {}};
	for(int i = 2; i <= 20; ++i)
	{
		REQUIRE(fx.db.add_checklist(fx.task, "List " + std::to_string(i), 1).has_value());
	}
	with_editor page{fx};
	auto&       panel = page.panel();

	panel.open_add_checklist_for_test();
	panel.type_checklist_name_for_test("One too many");
	panel.add_checklist_for_test();
	CHECK(panel.summary_text() == "A task can have at most 20 checklists.");
	CHECK(names_of(fx.db, fx.task).size() == 20);
	CHECK(field_value(panel, "checklist-add-name") == "One too many");
}

TEST_CASE("rename, and a stale rename keeps the typing", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-rename", {"a"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();
	const auto                  name  = id_of("checklist-", fx.checklist, "-name");

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-rename"));
	CHECK(field_value(panel, name) == "Shopping");
	CHECK(contains(render(panel), ">Name of Shopping<"));
	CHECK(find_by_id<Wt::WWidget>(panel, id_of("checklist-", fx.checklist, "-heading")) == nullptr);
	CHECK(panel.focus_target_for_test() == name);
	CHECK_FALSE(panel.has_draft());

	panel.rename_for_test(fx.checklist, "Groceries");
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Groceries"});
	CHECK(contains(page.activity(), "renamed the checklist Shopping to Groceries"));
	CHECK(find_by_id<Wt::WFormWidget>(panel, name) == nullptr);
	CHECK(text_of(panel, id_of("checklist-", fx.checklist, "-heading")) == "Groceries");

	// Another tab renames it while this one types.
	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-rename"));
	REQUIRE(fx.db.rename_checklist(fx.checklist, "Groceries", "Theirs", 1).has_value());
	panel.rename_for_test(fx.checklist, "Mine");
	CHECK(panel.summary_text() == "This checklist changed since it was shown.");
	CHECK(field_value(panel, name) == "Mine");
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Theirs"});
	CHECK(panel.has_draft());
	// Saved again, over what is stored now.
	click(panel, id_of("checklist-", fx.checklist, "-rename-save"));
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Mine"});

	// A blank name is refused on the field.
	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-rename"));
	panel.rename_for_test(fx.checklist, " ");
	CHECK(field_error(panel, name) == "Enter a name for the checklist.");
	click(panel, id_of("checklist-", fx.checklist, "-rename-cancel"));
	CHECK(find_by_id<Wt::WFormWidget>(panel, name) == nullptr);
	CHECK(panel.focus_target_for_test() == id_of("checklist-", fx.checklist, "-more"));
}

TEST_CASE("checklists move among themselves", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-move-checklist", {"a"}};
	const auto                  second = fx.db.add_checklist(fx.task, "Tools", 1).value();
	const auto                  third  = fx.db.add_checklist(fx.task, "Spares", 1).value();
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	// The first has no Move up, the last no Move down.
	panel.open_menu_for_test(fx.checklist);
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-move-up")) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-move-down")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", third, "-move-down")) == nullptr);
	// Nothing ticked: no Uncheck all.
	CHECK(
	  find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-uncheck-all"))->parent()->isHidden());

	panel.move_checklist_for_test(fx.checklist, +1);
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Tools", "Shopping", "Spares"});
	CHECK(toasts.said() == "Moved “Shopping” to position 2 of 3.");
	CHECK(panel.focus_target_for_test() == id_of("checklist-", fx.checklist, "-more"));
	panel.move_checklist_for_test(third, -1);
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Tools", "Spares", "Shopping"});
	// Drawn in the new order.
	const auto html = render(panel);
	CHECK(html.find(id_of("id=\"checklist-", second, "\"")) < html.find(id_of("id=\"checklist-", third, "\"")));
	CHECK(html.find(id_of("id=\"checklist-", third, "\"")) <
	      html.find(id_of("id=\"checklist-", fx.checklist, "\"")));
	// The add row stays last.
	CHECK(html.find(id_of("id=\"checklist-", fx.checklist, "\"")) < html.find("checklist-add-open"));
}

TEST_CASE("the checklist menu opens one at a time and closes on an outside press", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-menu", {"a"}};
	const auto                 second = fx.db.add_checklist(fx.task, "Tools", 1).value();
	with_editor                page{fx};
	auto&                      panel = page.panel();

	auto* const more = find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-more"));
	REQUIRE(more != nullptr);
	CHECK(more->attributeValue("aria-expanded") == "false");
	CHECK(more->attributeValue("aria-controls") == id_of("checklist-", fx.checklist, "-menu"));
	CHECK(contains(render(panel), "Actions for Shopping"));
	auto* const menu = find_by_id<Wt::WWidget>(panel, id_of("checklist-", fx.checklist, "-menu"));
	REQUIRE(menu != nullptr);
	CHECK(menu->isHidden());

	panel.open_menu_for_test(fx.checklist);
	CHECK_FALSE(menu->isHidden());
	CHECK(more->attributeValue("aria-expanded") == "true");
	CHECK(panel.menu_outside_armed_for_test());

	panel.open_menu_for_test(second);
	CHECK(menu->isHidden());
	CHECK_FALSE(find_by_id<Wt::WWidget>(panel, id_of("checklist-", second, "-menu"))->isHidden());

	panel.menu_outside_press_for_test().emit();
	CHECK(find_by_id<Wt::WWidget>(panel, id_of("checklist-", second, "-menu"))->isHidden());
	CHECK_FALSE(panel.menu_outside_armed_for_test());
}

TEST_CASE("Uncheck all asks first, then clears every tick", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-uncheck", {"a", "b", "c"}};
	REQUIRE(fx.db.set_ticked(fx.items[0], true, 1).has_value());
	REQUIRE(fx.db.set_ticked(fx.items[2], true, 1).has_value());
	with_editor page{fx};
	auto&       panel = page.panel();

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-uncheck-all"));
	CHECK(page.popup.is_asking("checklist-uncheck"));
	CHECK(contains(render(page.popup), "Uncheck every item in Shopping?"));
	CHECK(contains(render(page.popup),
	               "Every item ticked now is unticked, including any ticked since you opened this page."));
	CHECK(fx.item(fx.items[0]).checked);
	click(page.popup, "checklist-uncheck-safe");
	CHECK_FALSE(page.popup.is_open());
	CHECK(fx.item(fx.items[0]).checked);

	panel.uncheck_all_for_test(fx.checklist);
	CHECK_FALSE(fx.item(fx.items[0]).checked);
	CHECK_FALSE(fx.item(fx.items[2]).checked);
	CHECK(toasts.said() == "Unchecked 2 items.");
	CHECK(text_of(panel, id_of("checklist-", fx.checklist, "-count")) == "0 of 3");

	// Nothing ticked: the menu offers no Uncheck all; a tick here offers it again.
	auto uncheck_item = [&] {
		return find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-uncheck-all"))->parent();
	};
	panel.open_menu_for_test(fx.checklist);
	CHECK(uncheck_item()->isHidden());
	panel.open_menu_for_test(fx.checklist); // closes it
	panel.tick_for_test(fx.items[1], true);
	panel.open_menu_for_test(fx.checklist);
	CHECK_FALSE(uncheck_item()->isHidden());
}

TEST_CASE("Delete checklist asks naming its item count", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-delete-checklist", {"a", "b", "c"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-delete"));
	CHECK(page.popup.is_asking("checklist-delete"));
	CHECK(contains(render(page.popup), "Delete the checklist Shopping?"));
	CHECK(contains(render(page.popup), "It holds 3 items. They are deleted with it."));
	click(page.popup, "checklist-delete-safe");
	CHECK(names_of(fx.db, fx.task).size() == 1);

	panel.delete_checklist_for_test(fx.checklist);
	CHECK(names_of(fx.db, fx.task).empty());
	CHECK(find_by_id<Wt::WWidget>(panel, id_of("checklist-", fx.checklist)) == nullptr);
	CHECK(toasts.said() == "Deleted the checklist “Shopping”.");
	CHECK(contains(page.activity(), "deleted the checklist Shopping (3 items)"));
	// The section stays, for Add checklist.
	CHECK(find_by_id<Wt::WPushButton>(panel, "checklist-add-open") != nullptr);
}

TEST_CASE("Delete checklist's explanation for one item and none", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-delete-counts", {"a"}};
	const auto                 empty = fx.db.add_checklist(fx.task, "Empty", 1).value();
	with_editor                page{fx};
	auto&                      panel = page.panel();

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-delete"));
	CHECK(contains(render(page.popup), "It holds 1 item. It is deleted with it."));
	click(page.popup, "checklist-delete-safe");
	panel.open_menu_for_test(empty);
	click(panel, id_of("checklist-", empty, "-delete"));
	CHECK(contains(render(page.popup), "It holds no items."));
}

TEST_CASE("without a popup the checklist questions are asked in place", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-inline", {"a", "b"}};
	REQUIRE(fx.db.set_ticked(fx.items[0], true, 1).has_value());
	auto* const panel = fx.panel(app, coach_caps());

	panel->open_menu_for_test(fx.checklist);
	click(*panel, id_of("checklist-", fx.checklist, "-uncheck-all"));
	CHECK(find_by_id<Wt::WPushButton>(*panel, "checklist-uncheck-safe") != nullptr);
	click(*panel, "checklist-uncheck-action");
	CHECK_FALSE(fx.item(fx.items[0]).checked);
	CHECK(find_by_id<Wt::WPushButton>(*panel, "checklist-uncheck-action") == nullptr);

	panel->delete_checklist_for_test(fx.checklist);
	CHECK(fx.db.checklists_for(fx.task).empty());
	CHECK(toasts.said() == "Deleted the checklist “Shopping”.");
}

TEST_CASE("a review task offers no Add checklist", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"checklist-panel-review-add"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const auto review = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 1, {1});
	REQUIRE(review.has_value());

	tasks::task_editor editor{
	  db, review->id, tasks::permissions_for(coach_caps(), db.settings()), coach_caps(), fixed_actor(coach_caps()),
	  1,  users};
	CHECK(find_by_id<Wt::WWidget>(editor, "checklist-add-open") == nullptr);
	CHECK_FALSE(contains(render(editor), "checklist-add-open"));

	// An ordinary task offers it.
	const auto         plain = db.create_task(minimal_task("Pack for the event"), 1);
	tasks::task_editor ordinary{
	  db, plain, tasks::permissions_for(coach_caps(), db.settings()), coach_caps(), fixed_actor(coach_caps()),
	  1,  users};
	CHECK(find_by_id<Wt::WPushButton>(ordinary, "checklist-add-open") != nullptr);
}

TEST_CASE("a move refused as stale redraws the list, and the next move works on it", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-move-stale", {"a"}};
	const auto                  tools  = fx.db.add_checklist(fx.task, "Tools", 1).value();
	const auto                  spares = fx.db.add_checklist(fx.task, "Spares", 1).value();
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	// Another tab deletes Spares, the neighbour Tools would land beside.
	REQUIRE(fx.db.delete_checklist(spares, "Spares", 0, 1).has_value());
	panel.move_checklist_for_test(tools, +1);
	CHECK(panel.summary_text() == "This checklist changed since it was shown.");
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Shopping", "Tools"});
	CHECK(panel.focus_target_for_test() == id_of("checklist-", tools, "-more"));
	CHECK(find_by_id<Wt::WWidget>(panel, id_of("checklist-", spares)) == nullptr);
	// Shopping is now last but one of two: its menu offers Move down, not
	// the stale three-checklist one, and the move works on the order now.
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", tools, "-move-down")) == nullptr);

	panel.move_checklist_for_test(fx.checklist, +1);
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Tools", "Shopping"});
	CHECK(toasts.said() == "Moved “Shopping” to position 2 of 2.");
}

TEST_CASE("a delete confirmed after the checklist changed is refused and redraws it", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-delete-stale", {"a", "b"}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-delete"));
	REQUIRE(page.popup.is_asking("checklist-delete"));
	// Another tab adds an item while the question is open.
	REQUIRE(fx.db.add_items(fx.checklist, {"c"}).has_value());
	click(page.popup, "checklist-delete-action");
	CHECK(panel.summary_text() == "This checklist changed since it was shown.");
	CHECK(fx.texts() == std::vector<std::string>{"a", "b", "c"});
	CHECK(text_of(panel, id_of("checklist-", fx.checklist, "-count")) == "0 of 3");
	CHECK_FALSE(contains(page.activity(), "deleted the checklist"));

	// Renamed elsewhere: refused too.
	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-delete"));
	REQUIRE(fx.db.rename_checklist(fx.checklist, "Shopping", "Groceries", 1).has_value());
	click(page.popup, "checklist-delete-action");
	CHECK(panel.summary_text() == "This checklist changed since it was shown.");
	CHECK(fx.db.checklists_for(fx.task).size() == 1);
	CHECK(text_of(panel, id_of("checklist-", fx.checklist, "-heading")) == "Groceries");
}

TEST_CASE("a refusal inside a checklist question keeps the focus somewhere", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-question-focus", {"a"}};
	REQUIRE(fx.db.set_ticked(fx.items[0], true, 1).has_value());
	with_editor page{fx};
	auto&       panel = page.panel();

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-uncheck-all"));
	REQUIRE(page.popup.is_asking("checklist-uncheck"));
	REQUIRE(fx.db.delete_checklist(fx.checklist, "Shopping", 1, 1).has_value());
	// Where the closing popup sends the focus, read as it closes.
	auto* const dialog = dynamic_cast<ui::modal_dialog*>(page.popup.findById("task-confirm"));
	REQUIRE(dialog != nullptr);
	std::string focus_after;
	dialog->closed().connect([&] { focus_after = dialog->focus_after_for_test(); });
	click(page.popup, "checklist-uncheck-action");
	CHECK(panel.summary_text() == "This checklist changed since it was shown.");
	CHECK(focus_after == "task-checklists-summary");
}

TEST_CASE("Save ticks writes only the boxes changed from what was drawn", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-save-ticks", {"a", "b", "c"}};
	REQUIRE(fx.db.set_ticked(fx.items[2], true, 1).has_value());
	auto* const panel = fx.panel(app, coach_caps());
	const auto  a     = fx.items[0];
	const auto  b     = fx.items[1];
	const auto  c     = fx.items[2];

	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-", fx.checklist, "-save-ticks")) != nullptr);
	CHECK(contains(render(*panel), "in Shopping"));

	// Another tab ticks b and unticks c after this page was drawn.
	REQUIRE(fx.db.set_ticked(b, true, 9).has_value());
	REQUIRE(fx.db.set_ticked(c, false, 9).has_value());
	// This page's post: a ticked, b and c as they were drawn.
	panel->set_box_for_test(a, true);
	panel->save_ticks_for_test(fx.checklist);

	CHECK(fx.item(a).checked);
	CHECK(fx.item(a).checked_by == 1);
	CHECK(fx.item(b).checked);
	CHECK(fx.item(b).checked_by == 9);
	CHECK_FALSE(fx.item(c).checked);
	CHECK(toasts.said() == "Saved.");
	// Redrawn as stored.
	CHECK(find_by_id<Wt::WCheckBox>(*panel, id_of("checklist-item-", a, "-box"))->isChecked());
	CHECK(find_by_id<Wt::WCheckBox>(*panel, id_of("checklist-item-", b, "-box"))->isChecked());
	CHECK_FALSE(find_by_id<Wt::WCheckBox>(*panel, id_of("checklist-item-", c, "-box"))->isChecked());
	CHECK(text_of(*panel, id_of("checklist-", fx.checklist, "-count")) == "2 of 3");

	// Nothing changed since: nothing written.
	panel->save_ticks_for_test(fx.checklist);
	CHECK(toasts.said() == "Nothing to save.");
}

TEST_CASE("Save ticks after an item was deleted elsewhere says so and saves the rest", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	seeded           fx{"checklist-panel-save-ticks-gone", {"a", "b"}};
	auto* const      panel = fx.panel(app, coach_caps());

	REQUIRE(fx.db.delete_item(fx.items[1], "b").has_value());
	panel->set_box_for_test(fx.items[0], true);
	panel->set_box_for_test(fx.items[1], true);
	panel->save_ticks_for_test(fx.checklist);

	CHECK(fx.item(fx.items[0]).checked);
	CHECK(panel->summary_text() == "This checklist changed since it was shown.");
	CHECK(find_by_id<Wt::WWidget>(*panel, id_of("checklist-item-", fx.items[1])) == nullptr);
}

TEST_CASE("no menu without scripts: the actions are buttons and the questions in place", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-no-menu", {"a"}};
	const auto                  tools = fx.db.add_checklist(fx.task, "Tools", 1).value();
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	const auto html = render(panel);
	CHECK_FALSE(contains(html, id_of("checklist-", fx.checklist, "-more")));
	CHECK_FALSE(contains(html, id_of("checklist-", fx.checklist, "-menu")));
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-rename")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-move-up")) == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-move-down")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", tools, "-move-up")) != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(panel, id_of("checklist-", fx.checklist, "-delete")) != nullptr);
	// "+ Add checklist" is its name form, drawn open.
	CHECK(find_by_id<Wt::WPushButton>(panel, "checklist-add-open") == nullptr);
	CHECK(find_by_id<Wt::WFormWidget>(panel, "checklist-add-name") != nullptr);

	click(panel, id_of("checklist-", fx.checklist, "-delete"));
	CHECK_FALSE(page.popup.is_open());
	auto* const block = find_by_id<Wt::WContainerWidget>(panel, id_of("checklist-", fx.checklist));
	REQUIRE(block != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*block, "checklist-delete-safe") != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*block, "checklist-delete-action") != nullptr);
	click(panel, "checklist-delete-action");
	CHECK(names_of(fx.db, fx.task) == std::vector<std::string>{"Tools"});
	CHECK(toasts.said() == "Deleted the checklist “Shopping”.");
}

TEST_CASE("without scripts a box change alone writes nothing", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	seeded           fx{"checklist-panel-no-script-tick", {"a"}};
	auto* const      panel = fx.panel(app, coach_caps());

	panel->tick_for_test(fx.items[0], true);
	CHECK_FALSE(fx.item(fx.items[0]).checked);
}

TEST_CASE("without scripts another press keeps the boxes as posted and writes no tick", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	seeded           fx{"checklist-panel-no-script-keep", {"a", "b"}};
	auto* const      panel = fx.panel(app, coach_caps());

	// The post that adds an item carries a ticked box with it.
	panel->set_box_for_test(fx.items[0], true);
	panel->type_new_item_for_test(fx.checklist, "c");
	panel->add_item_for_test(fx.checklist);
	REQUIRE(panel->commit_pending().added == 1);
	CHECK(fx.texts() == std::vector<std::string>{"a", "b", "c"});
	CHECK_FALSE(fx.item(fx.items[0]).checked);
	// Still ticked on the page, unsaved; Save ticks saves it.
	CHECK(find_by_id<Wt::WCheckBox>(*panel, id_of("checklist-item-", fx.items[0], "-box"))->isChecked());
	panel->save_ticks_for_test(fx.checklist);
	CHECK(fx.item(fx.items[0]).checked);
	CHECK_FALSE(fx.item(fx.items[1]).checked);
}

TEST_CASE("without scripts Uncheck all also unticks a box ticked and not saved", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-no-script-uncheck", {"a", "b"}};
	REQUIRE(fx.db.set_ticked(fx.items[1], true, 1).has_value());
	auto* const panel = fx.panel(app, coach_caps());

	// The question's post carries a ticked a; its answer unchecks everything.
	panel->set_box_for_test(fx.items[0], true);
	panel->uncheck_all_for_test(fx.checklist);
	CHECK_FALSE(fx.item(fx.items[1]).checked);
	CHECK_FALSE(find_by_id<Wt::WCheckBox>(*panel, id_of("checklist-item-", fx.items[0], "-box"))->isChecked());
	panel->save_ticks_for_test(fx.checklist);
	CHECK(toasts.said() == "Nothing to save.");
	CHECK_FALSE(fx.item(fx.items[0]).checked);
}

// ---- Dragging an item (plan Task 6) ----

namespace
{
	std::string stamp_of(const std::vector<long long>& ids)
	{
		std::string out;
		for(const auto id: ids)
		{
			out += (out.empty() ? "" : ",") + std::to_string(id);
		}
		return out;
	}
} // namespace

TEST_CASE("a drop moves the item and refocuses its grip", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-drop", {"a", "b", "c"}};
	auto* const                 panel = fx.panel(app, coach_caps());
	const auto                  a = fx.items[0], b = fx.items[1], c = fx.items[2];

	panel->drop_for_test(std::to_string(fx.checklist), std::to_string(c), 0, stamp_of({a, b, c}));
	CHECK(fx.texts() == std::vector<std::string>{"c", "a", "b"});
	CHECK(toasts.said() == "Moved “c” to position 1 of 3.");
	CHECK(panel->focus_target_for_test() == id_of("checklist-item-", c, "-grip"));
	CHECK(find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", c, "-grip")) != nullptr);
	// The list is drawn as stored, with its new stamp.
	CHECK(contains(render(*panel), R"(data-checklist-build=")" + stamp_of({c, a, b}) + R"(")"));

	// A drop back in its own place writes and says nothing.
	toasts.clear();
	panel->drop_for_test(std::to_string(fx.checklist), std::to_string(c), 0, stamp_of({c, a, b}));
	CHECK(fx.texts() == std::vector<std::string>{"c", "a", "b"});
	CHECK(toasts.said().empty());
	CHECK(panel->summary_text().empty());
}

TEST_CASE("a drop in the quick look moves the item as on the page", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-drop-popup", {"a", "b", "c"}};
	const auto                  a = fx.items[0], b = fx.items[1], c = fx.items[2];
	auto* const                 popup = app.root()->addNew<tasks::checklist_panel>(
    fx.db, fx.task, tasks::permissions_for(coach_caps(), fx.db.settings()),
    tasks::checklist_panel_deps{.users = fx.users, .check = fixed_actor(coach_caps()), .viewer_id = 1});

	popup->drop_for_test(std::to_string(fx.checklist), std::to_string(a), 2, stamp_of({a, b, c}));
	CHECK(fx.texts() == std::vector<std::string>{"b", "c", "a"});
	CHECK(toasts.said() == "Moved “a” to position 3 of 3.");
	CHECK(popup->focus_target_for_test() == id_of("checklist-item-", a, "-grip"));

	// Still re-checked: c, drawn before where b lands, is deleted elsewhere.
	toasts.clear();
	REQUIRE(fx.db.delete_item(c, "c").has_value());
	popup->drop_for_test(std::to_string(fx.checklist), std::to_string(b), 1, stamp_of({b, c, a}));
	CHECK(popup->summary_text() == "This list changed since it was shown. Nothing was moved.");
	CHECK(fx.texts() == std::vector<std::string>{"b", "a"});
	CHECK(toasts.said().empty());
}

TEST_CASE("an item's moves are one stack, a gap where a move is not offered", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-stack", {"a", "b", "c"}};
	auto* const                panel = fx.panel(app, coach_caps());
	const auto                 html  = render(*panel);
	// Every row's actions end in one stack; the first and last hold a gap for
	// the move they do not have, so all three stacks line up.
	std::size_t stacks = 0;
	for(auto at = html.find("checklist-move-stack"); at != std::string::npos;
	    at      = html.find("checklist-move-stack", at + 1))
	{
		++stacks;
	}
	CHECK(stacks == 3);
	std::size_t gaps = 0;
	for(auto at = html.find("checklist-move-gap"); at != std::string::npos;
	    at      = html.find("checklist-move-gap", at + 1))
	{
		++gaps;
	}
	CHECK(gaps == 2);
	CHECK_FALSE(contains(html, "checklist-move-slot"));
	// Up and down of the middle row sit in the same stack, up first.
	auto* const up   = find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[1], "-up"));
	auto* const down = find_by_id<Wt::WPushButton>(*panel, id_of("checklist-item-", fx.items[1], "-down"));
	REQUIRE(up != nullptr);
	REQUIRE(down != nullptr);
	CHECK(up->parent() == down->parent());
	CHECK(up->parent()->styleClass() == "checklist-move-stack");
	auto* const stack = dynamic_cast<Wt::WContainerWidget*>(up->parent());
	REQUIRE(stack != nullptr);
	CHECK(stack->indexOf(up) == 0);
	CHECK(stack->indexOf(down) == 1);
}

TEST_CASE("a drop whose neighbours changed is refused and puts the list back", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-drop-stale", {"a", "b", "c"}};
	auto* const                 panel = fx.panel(app, coach_caps());
	const auto                  a = fx.items[0], b = fx.items[1], c = fx.items[2];

	// Another tab deletes b, the item drawn before where a lands.
	REQUIRE(fx.db.delete_item(b, "b").has_value());
	panel->drop_for_test(std::to_string(fx.checklist), std::to_string(a), 1, stamp_of({a, b, c}));
	CHECK(panel->summary_text() == "This list changed since it was shown. Nothing was moved.");
	CHECK(fx.texts() == std::vector<std::string>{"a", "c"});
	CHECK(toasts.said().empty());
	// Redrawn as stored: b is gone, and the grip is focused again.
	CHECK(find_by_id<Wt::WWidget>(*panel, id_of("checklist-item-", b)) == nullptr);
	CHECK(contains(render(*panel), R"(data-checklist-build=")" + stamp_of({a, c}) + R"(")"));
	CHECK(panel->focus_target_for_test() == id_of("checklist-item-", a, "-grip"));
}

TEST_CASE("a drop naming another checklist's item is ignored", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-drop-other", {"a", "b"}};
	const auto                  tools = fx.db.add_checklist(fx.task, "Tools", 1).value();
	const auto                  t     = fx.db.add_items(tools, {"x", "y"}).value();
	auto* const                 panel = fx.panel(app, coach_caps());

	// Tools' item, said to be in Shopping, with Shopping's stamp.
	panel->drop_for_test(std::to_string(fx.checklist), std::to_string(t[1]), 0, stamp_of(fx.items));
	// An unknown checklist, a junk item id and an unparsable build.
	panel->drop_for_test("999999", std::to_string(fx.items[1]), 0, stamp_of(fx.items));
	panel->drop_for_test(std::to_string(fx.checklist), "x1", 0, stamp_of(fx.items));
	panel->drop_for_test(std::to_string(fx.checklist), std::to_string(fx.items[1]), 0, "1,,2");
	panel->drop_for_test(std::to_string(fx.checklist), std::to_string(fx.items[1]), -1, stamp_of(fx.items));
	CHECK(fx.texts() == std::vector<std::string>{"a", "b", "x", "y"});
	CHECK(toasts.said().empty());
	CHECK(panel->summary_text().empty());
	CHECK(panel->focus_target_for_test().empty());
}

TEST_CASE("a grip on the page and in the quick look, never with one item", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-grip", {"a", "b"}};
	const auto                 single = fx.db.add_checklist(fx.task, "Single", 1).value();
	const auto                 only   = fx.db.add_items(single, {"x"}).value();

	auto* const page = fx.panel(app, coach_caps());
	CHECK(find_by_id<Wt::WPushButton>(*page, id_of("checklist-item-", fx.items[0], "-grip")) != nullptr);
	CHECK(contains(render(*page), "data-checklist-grip"));
	CHECK(find_by_id<Wt::WPushButton>(*page, id_of("checklist-item-", only[0], "-grip")) == nullptr);
	app.root()->removeWidget(page);

	auto* const popup = app.root()->addNew<tasks::checklist_panel>(
	  fx.db, fx.task, tasks::permissions_for(coach_caps(), fx.db.settings()),
	  tasks::checklist_panel_deps{.users = fx.users, .check = fixed_actor(coach_caps()), .viewer_id = 1});
	// The quick look draws the grip, its help and the drop bridge as the page
	// does: checklist.js lifts inside the open <dialog> (inDialog).
	CHECK(find_by_id<Wt::WPushButton>(*popup, id_of("checklist-item-", fx.items[0], "-grip")) != nullptr);
	CHECK(contains(render(*popup), "data-checklist-grip"));
	CHECK(contains(render(*popup), "checklist-grip-help"));
	CHECK(popup->drop_bridge_for_test() != nullptr);
	CHECK(find_by_id<Wt::WPushButton>(*popup, id_of("checklist-item-", only[0], "-grip")) == nullptr);
	app.root()->removeWidget(popup);

	// Nor for a viewer who may not edit.
	auto* const reader = app.root()->addNew<tasks::checklist_panel>(
	  fx.db, fx.task, tasks::permissions_for(auth::capabilities_for(auth::role::parent), fx.db.settings()),
	  tasks::checklist_panel_deps{.users = fx.users, .check = fixed_actor(coach_caps()), .viewer_id = 1});
	CHECK_FALSE(contains(render(*reader), "data-checklist-grip"));
	// Its bridge is there all the same, so grips drawn if it becomes editable
	// in place have somewhere to report; every drop is re-checked.
	CHECK(reader->drop_bridge_for_test() != nullptr);
}

TEST_CASE("a second panel's drop bridge takes its drops while the first is alive", "[checklist_panel]")
{
	// The quick look's Reload builds a new editor while the old one is retired,
	// still alive. The application keeps the first signal exposed under a name,
	// so two bridges under one id would leave every drop with the old one.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-two-bridges", {"a", "b"}};
	auto* const                retired    = fx.panel(app, coach_caps());
	auto* const                fresh      = fx.panel(app, coach_caps());
	auto* const                old_bridge = retired->drop_bridge_for_test();
	auto* const                new_bridge = fresh->drop_bridge_for_test();
	REQUIRE(old_bridge != nullptr);
	REQUIRE(new_bridge != nullptr);
	// A JSignal is exposed under "<its owner's id>.<its name>" (encodeCmd),
	// and WApplication::addExposedSignal never replaces a name already taken
	// (decodeExposedSignal, which would show it, is private): distinct names
	// are what let the fresh bridge's drops reach it.
	CHECK(old_bridge->id() != new_bridge->id());
	CHECK(old_bridge->dropped().encodeCmd() != new_bridge->dropped().encodeCmd());
	CHECK(new_bridge->dropped().encodeCmd().ends_with(".checklistDrop"));
}

// ---- Live updates (plan Task 8) ----

namespace
{
	// A tick as northtown_app hands it to the task page.
	void tick_page(tasks::task_editor& editor, ui::live_facts facts = {})
	{
		editor.set_live_facts(std::move(facts));
		editor.live_update();
	}

	Wt::WWidget* widget_of(Wt::WWidget& root, const std::string& id)
	{
		return find_by_id<Wt::WWidget>(root, id);
	}
} // namespace

TEST_CASE("live: a tick elsewhere is drawn in place and the task form stays clean", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-live-tick", {"a", "b"}};
	REQUIRE(fx.db.set_ticked(fx.items[0], true, 1).has_value());
	const auto tools     = fx.db.add_checklist(fx.task, "Tools", 1).value();
	const auto tool_item = fx.db.add_items(tools, {"Wrench"}).value();
	const auto sam       = fx.users.create_user("sam", "Sam Okafor", auth::role::mentor, auth::actor::system());
	REQUIRE(sam.has_value());
	with_editor page{fx};
	auto&       panel   = page.panel();
	const auto  version = fx.db.find_task(fx.task)->version;

	auto* const tools_block = widget_of(panel, id_of("checklist-", tools));
	auto* const box_b       = find_by_id<Wt::WCheckBox>(panel, id_of("checklist-item-", fx.items[1], "-box"));
	REQUIRE(tools_block != nullptr);
	REQUIRE(box_b != nullptr);
	REQUIRE_FALSE(box_b->isChecked());

	REQUIRE(fx.db.set_ticked(fx.items[1], true, sam->user_id).has_value());
	tick_page(page.editor);

	// The same box, ticked in place, with who ticked it and the count.
	CHECK(find_by_id<Wt::WCheckBox>(panel, id_of("checklist-item-", fx.items[1], "-box")) == box_b);
	CHECK(box_b->isChecked());
	CHECK(contains(text_of(panel, id_of("checklist-item-", fx.items[1], "-by")), "Sam Okafor · "));
	CHECK(text_of(panel, id_of("checklist-", fx.checklist, "-count")) == "2 of 2");
	CHECK(widget_of(panel, id_of("checklist-", tools)) == tools_block);
	CHECK(find_by_id<Wt::WCheckBox>(panel, id_of("checklist-item-", tool_item[0], "-box")) != nullptr);
	CHECK_FALSE(page.editor.has_unsaved_work());
	CHECK(fx.db.find_task(fx.task)->version == version);
	CHECK(toasts.said().empty());
	CHECK(panel.summary_text().empty());

	// Unticked elsewhere: the box and its words go back in place.
	REQUIRE(fx.db.set_ticked(fx.items[0], false, sam->user_id).has_value());
	tick_page(page.editor);
	CHECK_FALSE(find_by_id<Wt::WCheckBox>(panel, id_of("checklist-item-", fx.items[0], "-box"))->isChecked());
	CHECK(text_of(panel, id_of("checklist-item-", fx.items[0], "-by")).empty());
	CHECK(text_of(panel, id_of("checklist-", fx.checklist, "-count")) == "1 of 2");
}

TEST_CASE("live: typing in the add field and an open edit survive a redraw", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-live-typing", {"a", "b"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	panel.type_new_item_for_test(fx.checklist, "Spare bolts");
	panel.open_edit_for_test(fx.items[0]);
	panel.type_edit_for_test(fx.items[0], "a, typed");
	auto* const add_field  = widget_of(panel, id_of("checklist-", fx.checklist, "-new"));
	auto* const edit_field = find_by_id<Wt::WFormWidget>(panel, id_of("checklist-item-", fx.items[0], "-field"));
	REQUIRE(add_field != nullptr);
	REQUIRE(edit_field != nullptr);

	const auto focused_by_press = panel.focus_target_for_test();
	const auto added            = fx.db.add_items(fx.checklist, {"c"}).value();
	REQUIRE(fx.db.set_ticked(fx.items[1], true, 2).has_value());
	REQUIRE(fx.db.edit_item(fx.items[0], "a", "a, theirs").has_value());
	tick_page(page.editor, {.focused_id = id_of("checklist-item-", fx.items[0], "-field")});

	CHECK(widget_of(panel, id_of("checklist-item-", added[0])) != nullptr);
	CHECK(find_by_id<Wt::WCheckBox>(panel, id_of("checklist-item-", fx.items[1], "-box"))->isChecked());
	CHECK(text_of(panel, id_of("checklist-", fx.checklist, "-count")) == "1 of 3");
	CHECK(panel.new_item_text_for_test(fx.checklist) == "Spare bolts");
	CHECK(widget_of(panel, id_of("checklist-", fx.checklist, "-new")) == add_field);
	CHECK(find_by_id<Wt::WFormWidget>(panel, id_of("checklist-item-", fx.items[0], "-field")) == edit_field);
	CHECK(edit_field->valueText().toUTF8() == "a, typed");
	CHECK(panel.focus_target_for_test() == focused_by_press);
	CHECK(panel.summary_text().empty());
	CHECK(toasts.said().empty());

	// The edit was opened over "a": its Save is still refused as stale.
	panel.save_edit_for_test(fx.items[0]);
	CHECK(panel.summary_text() == "This checklist changed since it was shown.");
	CHECK(fx.item(fx.items[0]).text == "a, theirs");

	// An item deleted elsewhere while its edit is open keeps the edit's typing.
	panel.type_edit_for_test(fx.items[0], "a, mine");
	REQUIRE(fx.db.delete_item(fx.items[0], "a, theirs").has_value());
	tick_page(page.editor);
	CHECK(find_by_id<Wt::WFormWidget>(panel, id_of("checklist-item-", fx.items[0], "-field")) != nullptr);
	CHECK(panel.new_item_text_for_test(fx.checklist) == "Spare bolts");
	CHECK(text_of(panel, "task-checklists-summary-note").empty());
}

TEST_CASE("live: a checklist added and one deleted elsewhere appear and go", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-live-structure", {"a"}};
	const auto                  tools = fx.db.add_checklist(fx.task, "Tools", 1).value();
	with_editor                 page{fx};
	auto&                       panel       = page.panel();
	auto* const                 tools_block = widget_of(panel, id_of("checklist-", tools));
	panel.type_new_item_for_test(tools, "Hammer");

	REQUIRE(fx.db.delete_checklist(fx.checklist, "Shopping", 1, 2).has_value());
	const auto spares = fx.db.add_checklist(fx.task, "Spares", 2).value();
	REQUIRE(fx.db.add_items(spares, {"Bolt"}).has_value());
	tick_page(page.editor);

	CHECK(widget_of(panel, id_of("checklist-", fx.checklist)) == nullptr);
	CHECK(widget_of(panel, id_of("checklist-", tools)) == tools_block);
	CHECK(panel.new_item_text_for_test(tools) == "Hammer");
	auto* const spares_block = widget_of(panel, id_of("checklist-", spares));
	REQUIRE(spares_block != nullptr);
	CHECK(text_of(panel, id_of("checklist-", spares, "-count")) == "0 of 1");
	// In the stored order, before "+ Add checklist".
	auto* const list = tools_block->parent();
	REQUIRE(list != nullptr);
	CHECK(list->children().at(0) == tools_block);
	CHECK(list->children().at(1) == spares_block);
	CHECK(find_by_id<Wt::WPushButton>(*list->children().at(2), "checklist-add-open") != nullptr);

	// Moved elsewhere: the blocks follow, the same widgets.
	REQUIRE(fx.db.move_checklist(spares, 0, {tools, spares}).has_value());
	tick_page(page.editor);
	CHECK(list->children().at(0) == spares_block);
	CHECK(list->children().at(1) == tools_block);
	CHECK(panel.new_item_text_for_test(tools) == "Hammer");
	CHECK(toasts.said().empty());
	CHECK(panel.summary_text().empty());
}

TEST_CASE("live: nothing changed redraws nothing", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-live-nothing", {"a", "b"}};
	const auto                 tools = fx.db.add_checklist(fx.task, "Tools", 1).value();
	with_editor                page{fx};
	auto&                      panel = page.panel();
	std::vector<Wt::WWidget*>  before;
	for(const auto& id: {id_of("checklist-", fx.checklist), id_of("checklist-", tools),
	                     id_of("checklist-item-", fx.items[0]), id_of("checklist-item-", fx.items[1]),
	                     id_of("checklist-", fx.checklist, "-heading"), std::string{"checklist-add-open"}})
	{
		before.push_back(widget_of(panel, id));
		REQUIRE(before.back() != nullptr);
	}
	tick_page(page.editor);
	tick_page(page.editor);
	std::size_t at = 0;
	for(const auto& id: {id_of("checklist-", fx.checklist), id_of("checklist-", tools),
	                     id_of("checklist-item-", fx.items[0]), id_of("checklist-item-", fx.items[1]),
	                     id_of("checklist-", fx.checklist, "-heading"), std::string{"checklist-add-open"}})
	{
		CHECK(widget_of(panel, id) == before.at(at++));
	}
}

TEST_CASE("live: archived elsewhere, the checklists turn read-only", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-live-archived", {"a"}};
	with_editor                page{fx};
	auto&                      panel = page.panel();
	REQUIRE(widget_of(panel, id_of("checklist-", fx.checklist, "-new")) != nullptr);

	REQUIRE(fx.db.archive_task(fx.task, fx.db.find_task(fx.task)->version, 2).has_value());
	tick_page(page.editor);

	auto* const box = find_by_id<Wt::WCheckBox>(panel, id_of("checklist-item-", fx.items[0], "-box"));
	REQUIRE(box != nullptr);
	CHECK_FALSE(box->isEnabled());
	CHECK(widget_of(panel, id_of("checklist-", fx.checklist, "-new")) == nullptr);
	CHECK(widget_of(panel, id_of("checklist-", fx.checklist, "-more")) == nullptr);
	CHECK(widget_of(panel, "checklist-add-open") == nullptr);
	CHECK(widget_of(panel, id_of("checklist-item-", fx.items[0], "-edit")) == nullptr);
}

TEST_CASE("live: edit_details taken away turns the checklists read-only", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-live-revoked", {"a"}};
	with_editor                page{fx, auth::capabilities_for(auth::role::student)};
	auto&                      panel = page.panel();
	REQUIRE(widget_of(panel, id_of("checklist-", fx.checklist, "-new")) != nullptr);

	auto settings                      = fx.db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(fx.db.update_settings(settings, 1).has_value());
	tick_page(page.editor);

	CHECK_FALSE(find_by_id<Wt::WCheckBox>(panel, id_of("checklist-item-", fx.items[0], "-box"))->isEnabled());
	CHECK(widget_of(panel, id_of("checklist-", fx.checklist, "-new")) == nullptr);
	CHECK(panel.summary_text().empty());
}

TEST_CASE("live: an open menu, question or rename holds its checklist until it closes", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-live-menu", {"a", "b"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();
	const auto                  count = [&] { return text_of(panel, id_of("checklist-", fx.checklist, "-count")); };

	// The "⋯" menu open: nothing in its checklist changes under it.
	panel.open_menu_for_test(fx.checklist);
	REQUIRE(fx.db.set_ticked(fx.items[0], true, 2).has_value());
	tick_page(page.editor);
	CHECK(panel.menu_outside_armed_for_test());
	CHECK_FALSE(widget_of(panel, id_of("checklist-", fx.checklist, "-menu"))->isHidden());
	CHECK(count() == "0 of 2");
	panel.open_menu_for_test(fx.checklist); // closes it
	tick_page(page.editor);
	CHECK(count() == "1 of 2");

	// Delete checklist's question open: the checklist stays as the question named it.
	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-delete"));
	REQUIRE(page.popup.is_asking("checklist-delete"));
	REQUIRE(fx.db.set_ticked(fx.items[1], true, 2).has_value());
	tick_page(page.editor);
	CHECK(page.popup.is_asking("checklist-delete"));
	CHECK(count() == "1 of 2");
	click(page.popup, "checklist-delete-safe");
	tick_page(page.editor);
	CHECK(count() == "2 of 2");

	// An open rename keeps its field and typing; the count still follows.
	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-rename"));
	auto* const name_field = find_by_id<Wt::WFormWidget>(panel, id_of("checklist-", fx.checklist, "-name"));
	REQUIRE(name_field != nullptr);
	name_field->setValueText("Groceries");
	REQUIRE(fx.db.rename_checklist(fx.checklist, "Shopping", "Errands", 2).has_value());
	REQUIRE(fx.db.set_ticked(fx.items[1], false, 2).has_value());
	tick_page(page.editor);
	CHECK(find_by_id<Wt::WFormWidget>(panel, id_of("checklist-", fx.checklist, "-name")) == name_field);
	CHECK(name_field->valueText().toUTF8() == "Groceries");
	CHECK(count() == "1 of 2");
	CHECK(toasts.said().empty());
}

TEST_CASE("live: a review task's editor never shows checklists", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"checklist-panel-live-review"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const auto review = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 1, {1});
	REQUIRE(review.has_value());

	tasks::task_editor editor{
	  db, review->id, tasks::permissions_for(coach_caps(), db.settings()), coach_caps(), fixed_actor(coach_caps()),
	  1,  users};
	tick_page(editor);
	CHECK_FALSE(contains(render(editor), "task-checklists"));
}

TEST_CASE("live: a reader's empty panel is hidden, and shown once a checklist is added elsewhere",
          "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"checklist-panel-live-empty-reader"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const auto                 task   = db.create_task(minimal_task("Sweep the shop"), 1);
	const auto                 parent = auth::capabilities_for(auth::role::parent);
	tasks::task_editor editor{db, task, tasks::permissions_for(parent, db.settings()), parent, fixed_actor(parent),
	                          3,  users};
	auto* const        panel = find_by_id<tasks::checklist_panel>(editor, "task-checklists");
	REQUIRE(panel != nullptr);
	CHECK(panel->isHidden());

	const auto checklist = db.add_checklist(task, "Brooms", 1).value();
	REQUIRE(db.add_items(checklist, {"Push broom"}).has_value());
	tick_page(editor);

	CHECK_FALSE(panel->isHidden());
	CHECK(widget_of(*panel, id_of("checklist-", checklist)) != nullptr);
	CHECK(text_of(*panel, id_of("checklist-", checklist, "-count")) == "0 of 1");
	CHECK(widget_of(*panel, "checklist-add-open") == nullptr);

	// Deleted again elsewhere: hidden again.
	REQUIRE(db.delete_checklist(checklist, "Brooms", 1, 1).has_value());
	tick_page(editor);
	CHECK(panel->isHidden());
}

TEST_CASE("live: an editable panel with no checklist turned read-only is hidden", "[checklist_panel][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"checklist-panel-live-empty-archived"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const auto                 task = db.create_task(minimal_task("Sweep the shop"), 1);
	tasks::task_editor         editor{
    db, task, tasks::permissions_for(coach_caps(), db.settings()), coach_caps(), fixed_actor(coach_caps()),
    1,  users};
	auto* const panel = find_by_id<tasks::checklist_panel>(editor, "task-checklists");
	REQUIRE(panel != nullptr);
	CHECK_FALSE(panel->isHidden());

	REQUIRE(db.archive_task(task, db.find_task(task)->version, 2).has_value());
	tick_page(editor);
	CHECK(panel->isHidden());
}

TEST_CASE("an edit's words moved by Rename are said then, and not again at the next press", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-moved-note", {"a", "b"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	panel.open_edit_for_test(fx.items[0]);
	panel.type_edit_for_test(fx.items[0], "a, mine");
	REQUIRE(fx.db.delete_item(fx.items[0], "a").has_value());
	tick_page(page.editor); // keeps the edit row

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-rename"));
	CHECK(panel.new_item_text_for_test(fx.checklist) == "a, mine");
	CHECK(text_of(panel, "task-checklists-summary-note") == "Your words were put in Add an item.");

	click(panel, id_of("checklist-", fx.checklist, "-rename-cancel"));
	panel.add_item_for_test(fx.checklist);
	// The moved words were said by the rename's press; the add's note is its own.
	CHECK(toasts.said() == "Added.");
	CHECK(text_of(panel, "task-checklists-summary-note") == "Save changes to keep it.");
}

TEST_CASE("an add refused because its checklist was deleted elsewhere says the text was not added",
          "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-gone-add", {"a"}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	panel.type_new_item_for_test(fx.checklist, "one\ntwo\nthree");
	REQUIRE(fx.db.delete_checklist(fx.checklist, "Shopping", 1, 2).has_value());
	panel.add_item_for_test(fx.checklist);

	CHECK(panel.summary_text() == "This checklist changed since it was shown.");
	CHECK(text_of(panel, "task-checklists-summary-note") ==
	      "That checklist was deleted elsewhere; your text was not added.");
}

TEST_CASE("a paste refused names the line as typed, blank lines counted", "[checklist_panel]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-paste-line", {}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	panel.type_new_item_for_test(fx.checklist, "ok\n\n" + std::string(201, 'x'));
	panel.add_item_for_test(fx.checklist);
	CHECK(panel.summary_text() == "Line 3: An item can be at most 200 characters.");
}

// ── Pending items and the task's Save changes (2026-12-19-checklist-polish-design.md, decision 1) ──

namespace
{
	// Another person's edit of the task's description: it moves the task's version.
	void edit_elsewhere(seeded& fx, const std::string& description)
	{
		const auto           now = fx.db.find_task(fx.task);
		tasks::update_fields edit;
		edit.title        = now->title;
		edit.description  = description;
		edit.type_id      = now->type_id;
		edit.start_date   = now->start_date;
		edit.end_date     = now->end_date;
		edit.assignee_ids = now->assignee_ids;
		REQUIRE(fx.db.update_task(fx.task, edit, now->version, 2).has_value());
	}

	void add_pending(tasks::checklist_panel& panel, long long checklist, const std::string& text)
	{
		panel.type_new_item_for_test(checklist, text);
		panel.add_item_for_test(checklist);
	}
} // namespace

TEST_CASE("pending items are named on the save bar and are unsaved work", "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-unsaved", {"a"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK_FALSE(page.editor.has_unsaved_work());
	add_pending(panel, fx.checklist, "Spare bolts");
	CHECK(page.editor.unsaved_text_for_test() == "Unsaved changes: 1 checklist item.");
	CHECK(page.editor.has_unsaved_work());
	page.editor.set_title_for_test("Pack for the big event");
	add_pending(panel, fx.checklist, "Zip ties");
	CHECK(page.editor.unsaved_text_for_test() == "Unsaved changes: Title and 2 checklist items.");

	// Removing them all leaves only the title.
	panel.remove_pending_for_test(1);
	panel.remove_pending_for_test(2);
	CHECK(page.editor.unsaved_text_for_test() == "Unsaved changes: Title.");
	page.editor.set_title_for_test("Pack for the event");
	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK_FALSE(page.editor.has_unsaved_work());
}

TEST_CASE("Save writes the fields, then the pending items, raising the version once", "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-save", {"a"}};
	with_editor                 page{fx};
	auto&                       panel   = page.panel();
	const auto                  version = fx.db.find_task(fx.task)->version;

	page.editor.set_title_for_test("Pack for the big event");
	add_pending(panel, fx.checklist, "Spare bolts\nZip ties");
	page.editor.save_for_test();

	CHECK(fx.db.find_task(fx.task)->title == "Pack for the big event");
	CHECK(fx.db.find_task(fx.task)->version == version + 1);
	CHECK(fx.texts() == std::vector<std::string>{"a", "Spare bolts", "Zip ties"});
	CHECK(panel.pending_count() == 0);
	CHECK(toasts.said() == "Saved.");
	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK_FALSE(page.editor.has_unsaved_work());
}

TEST_CASE("a Save with only pending items writes only them, whatever changed the task since",
          "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-only", {"a"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	add_pending(panel, fx.checklist, "Spare bolts");
	edit_elsewhere(fx, "Theirs");
	const auto version = fx.db.find_task(fx.task)->version;
	page.editor.save_for_test();

	CHECK(fx.texts() == std::vector<std::string>{"a", "Spare bolts"});
	CHECK(fx.db.find_task(fx.task)->version == version);
	CHECK(fx.db.find_task(fx.task)->description == "Theirs");
	CHECK_FALSE(page.editor.has_conflict_detail());
	CHECK(toasts.said() == "Saved.");
	CHECK(page.editor.summary_text().empty());
	CHECK_FALSE(page.editor.has_unsaved_work());
}

TEST_CASE("a Save refused as stale keeps the pending items unwritten", "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-pending-stale", {"a"}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	page.editor.set_title_for_test("Mine");
	add_pending(panel, fx.checklist, "Spare bolts");
	edit_elsewhere(fx, "Theirs");
	page.editor.save_for_test();

	CHECK(page.editor.has_conflict_detail());
	CHECK(fx.texts() == std::vector<std::string>{"a"});
	CHECK(panel.pending_count() == 1);
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") != nullptr);
	// Theirs adopted under the fields: the description typed (as loaded) now
	// differs from it too.
	CHECK(page.editor.unsaved_text_for_test() == "Unsaved changes: Title, Description and 1 checklist item.");

	// Saved again: the deliberate overwrite writes the items too.
	page.editor.save_for_test();
	CHECK(fx.db.find_task(fx.task)->title == "Mine");
	CHECK(fx.texts() == std::vector<std::string>{"a", "Spare bolts"});
	CHECK(panel.pending_count() == 0);
}

TEST_CASE("pending items whose checklist went are refused in the save bar's summary, the fields saved",
          "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-save-gone", {"a"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	page.editor.set_title_for_test("Pack for the big event");
	add_pending(panel, fx.checklist, "Spare bolts");
	REQUIRE(fx.db.delete_checklist(fx.checklist, "Shopping", 1, 2).has_value());
	page.editor.save_for_test();

	CHECK(fx.db.find_task(fx.task)->title == "Pack for the big event");
	CHECK(page.editor.summary_text() == "These items weren't added: the checklist “Shopping” was deleted.");
	// The fields were saved and the items were not: the toast says which.
	CHECK(toasts.shows("Saved the task's fields."));
	CHECK_FALSE(toasts.shows("Saved."));
	CHECK(panel.pending_count() == 1);
	CHECK(page.editor.unsaved_text_for_test() == "Unsaved changes: 1 checklist item.");
	CHECK(page.editor.has_unsaved_work());
}

TEST_CASE("Revert changes discards the pending items with the fields", "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-revert", {"a"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	page.editor.set_title_for_test("Mine");
	add_pending(panel, fx.checklist, "Spare bolts\nZip ties");
	page.editor.revert_for_test();

	CHECK(panel.pending_count() == 0);
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-2") == nullptr);
	CHECK(page.editor.title_value() == "Pack for the event");
	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK_FALSE(page.editor.has_unsaved_work());
	CHECK(fx.texts() == std::vector<std::string>{"a"});
}

TEST_CASE("live: a tick redraws a checklist around its pending items", "[checklist_panel][pending][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-pending-live", {"a", "b"}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	add_pending(panel, fx.checklist, "Mine");
	auto* const pending_row = find_by_id<Wt::WWidget>(panel, "checklist-pending-1");
	REQUIRE(pending_row != nullptr);

	// Elsewhere: an item added, one deleted, one ticked.
	const auto theirs = fx.db.add_items(fx.checklist, {"Theirs"}).value();
	REQUIRE(fx.db.delete_item(fx.items[0], "a").has_value());
	REQUIRE(fx.db.set_ticked(fx.items[1], true, 2).has_value());
	tick_page(page.editor);

	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") == pending_row);
	CHECK(panel.pending_count() == 1);
	const auto html = render(panel);
	CHECK(html.find(id_of("checklist-item-", theirs[0])) < html.find("checklist-pending-1"));
	CHECK(html.find(id_of("checklist-item-", fx.items[1])) < html.find(id_of("checklist-item-", theirs[0])));
	CHECK(page.editor.unsaved_text_for_test() == "Unsaved changes: 1 checklist item.");

	// Deleted elsewhere: the block stays drawn while it holds them.
	REQUIRE(fx.db.delete_checklist(fx.checklist, "Shopping", 2, 2).has_value());
	tick_page(page.editor);
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") != nullptr);
	CHECK(panel.pending_count() == 1);
}

TEST_CASE("without scripts pending items survive other presses and are written by Save changes",
          "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};
	seeded           fx{"checklist-panel-pending-no-script", {"a", "b"}};
	with_editor      page{fx};
	auto&            panel = page.panel();

	add_pending(panel, fx.checklist, "c");
	// Another press (an item moved) redraws the checklist: the pending item stays.
	panel.move_item_for_test(fx.items[0], +1);
	CHECK(fx.texts() == std::vector<std::string>{"b", "a"});
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") != nullptr);
	add_pending(panel, fx.checklist, "d");
	page.editor.save_for_test();
	CHECK(fx.texts() == std::vector<std::string>{"b", "a", "c", "d"});
	CHECK(panel.pending_count() == 0);
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") == nullptr);
}

TEST_CASE("a pending row reads its words, then Not saved, never run together", "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-pending-separator", {}};
	auto* const                panel = fx.panel(app, coach_caps());

	add_pending(*panel, fx.checklist, "Spare bolts");
	auto* const row = find_by_id<Wt::WContainerWidget>(*panel, "checklist-pending-1");
	REQUIRE(row != nullptr);
	const auto html = render(*row);
	const auto text = html.find(">Spare bolts<");
	const auto gap  = html.find(R"(class="visually-hidden">, <)");
	const auto pill = html.find(">Not saved<");
	REQUIRE(gap != std::string::npos);
	CHECK(text < gap);
	CHECK(gap < pill);
}

TEST_CASE("Delete checklist with pending items asks about them and never says deleted elsewhere",
          "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-own-delete", {"a"}};
	const auto                  empty = fx.db.add_checklist(fx.task, "Empty", 1).value();
	with_editor                 page{fx};
	auto&                       panel   = page.panel();
	int                         changes = 0;
	panel.pending_changed().connect([&] { ++changes; });

	add_pending(panel, fx.checklist, "Spare bolts\nZip ties");
	add_pending(panel, empty, "Tape");
	REQUIRE(panel.pending_count() == 3);
	changes = 0;

	panel.open_menu_for_test(fx.checklist);
	click(panel, id_of("checklist-", fx.checklist, "-delete"));
	CHECK(contains(render(page.popup),
	               "It holds 1 item. It is deleted with it. It holds 2 items not saved yet, which go with it."));
	click(page.popup, "checklist-delete-safe");
	panel.open_menu_for_test(empty);
	click(panel, id_of("checklist-", empty, "-delete"));
	CHECK(contains(render(page.popup), "It holds 1 item not saved yet, which goes with it."));
	CHECK_FALSE(contains(render(page.popup), "It holds no items."));
	click(page.popup, "checklist-delete-safe");

	panel.delete_checklist_for_test(fx.checklist);
	CHECK(toasts.said() == "Deleted the checklist “Shopping”.");
	CHECK(text_of(panel, "task-checklists-summary-note").empty());
	CHECK(panel.pending_by_checklist() == std::map<long long, std::vector<std::string>>{{empty, {"Tape"}}});
	CHECK(changes == 1);
	CHECK(page.editor.unsaved_text_for_test() == "Unsaved changes: 1 checklist item.");

	panel.delete_checklist_for_test(empty);
	CHECK(text_of(panel, "task-checklists-summary-note").empty());
	CHECK(panel.pending_count() == 0);
	CHECK(changes == 2);
	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK_FALSE(page.editor.has_unsaved_work());
}

TEST_CASE("a press that finds edit_details gone keeps the pending items' words in the note",
          "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-pending-revoked", {"a"}};
	with_editor                page{fx, auth::capabilities_for(auth::role::student)};
	auto&                      panel   = page.panel();
	int                        changes = 0;
	panel.pending_changed().connect([&] { ++changes; });

	add_pending(panel, fx.checklist, "Spare bolts\nZip ties");
	REQUIRE(panel.pending_count() == 2);
	changes                            = 0;
	auto settings                      = fx.db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(fx.db.update_settings(settings, 1).has_value());

	panel.tick_for_test(fx.items[0], true);
	CHECK(panel.summary_text() == "You are no longer permitted to edit this task's details.");
	CHECK(text_of(panel, "task-checklists-summary-note") == "These items weren't added: “Spare bolts”, “Zip ties”.");
	CHECK(panel.pending_count() == 0);
	CHECK(changes == 1);
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") == nullptr);
	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK(fx.texts() == std::vector<std::string>{"a"});
}

TEST_CASE("live: archived elsewhere, the pending items' words are kept in the note",
          "[checklist_panel][pending][live]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-pending-live-archived", {"a"}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	add_pending(panel, fx.checklist, "Mine");
	REQUIRE(fx.db.archive_task(fx.task, fx.db.find_task(fx.task)->version, 2).has_value());
	tick_page(page.editor);

	CHECK(find_by_id<Wt::WWidget>(panel, id_of("checklist-", fx.checklist, "-new")) == nullptr);
	CHECK(panel.pending_count() == 0);
	CHECK(find_by_id<Wt::WWidget>(panel, "checklist-pending-1") == nullptr);
	CHECK(text_of(panel, "task-checklists-summary-note") == "This item wasn't added: “Mine”.");
	CHECK(panel.summary_text().empty());
	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
}

TEST_CASE("a pending-only Save on a task archived since turns the checklists read-only and keeps the words",
          "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	seeded                      fx{"checklist-panel-pending-save-archived", {"a"}};
	with_editor                 page{fx};
	auto&                       panel = page.panel();

	add_pending(panel, fx.checklist, "Spare bolts\nZip ties");
	REQUIRE(fx.db.archive_task(fx.task, fx.db.find_task(fx.task)->version, 2).has_value());
	page.editor.save_for_test();

	CHECK(page.editor.summary_text() == "This task was not saved: it has been archived, and an archived task is "
	                                    "read-only. Reload the page to see it as it now stands.");
	CHECK(text_of(page.editor, "task-editor-summary-note") ==
	      "These items weren't added: “Spare bolts”, “Zip ties”.");
	CHECK(panel.pending_count() == 0);
	CHECK(find_by_id<Wt::WWidget>(panel, id_of("checklist-", fx.checklist, "-new")) == nullptr);
	CHECK(page.editor.unsaved_text_for_test() == "No unsaved changes.");
	CHECK_FALSE(toasts.shows("Saved."));
	CHECK(fx.texts() == std::vector<std::string>{"a"});
}

TEST_CASE("Revert's question says the added checklist items are removed", "[checklist_panel][pending]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-pending-revert-words", {"a"}};
	with_editor                page{fx};
	auto&                      panel = page.panel();

	add_pending(panel, fx.checklist, "Spare bolts\nZip ties");
	click(page.editor, "task-revert");
	CHECK(contains(render(page.popup), "Revert your changes to 2 checklist items?"));
	CHECK(contains(render(page.popup), "The checklist items you added are removed."));
	click(page.popup, "task-revert-safe");

	page.editor.set_title_for_test("Mine");
	click(page.editor, "task-revert");
	CHECK(contains(render(page.popup), "Revert your changes to Title and 2 checklist items?"));
	CHECK(contains(render(page.popup), "The fields go back to what was last saved, what you typed in them is "
	                                   "lost, and the checklist items you added are removed."));
}

TEST_CASE("a retired panel's menu signal never shadows the new panel's", "[checklist_panel]")
{
	// As the drop bridges: the quick look's Reload builds a new editor while
	// the old one is retired, still alive, both panels "task-checklists".
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	seeded                     fx{"checklist-panel-two-menus", {"a"}};
	auto* const                retired = fx.panel(app, coach_caps());
	auto* const                fresh   = fx.panel(app, coach_caps());
	CHECK(retired->id() == fresh->id());
	CHECK(retired->menu_outside_press_for_test().encodeCmd() != fresh->menu_outside_press_for_test().encodeCmd());
	CHECK(fresh->menu_outside_press_for_test().encodeCmd().ends_with(".checklistMenuOutside"));
}
