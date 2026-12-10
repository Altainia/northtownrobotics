#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "tasks/task_editor.hpp"
#include "tasks_test_fixture.hpp"
#include "actor_check_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// The widget carrying a given DOM id, or null. Mirrors
	// admin_test_fixture.hpp's own helper: Wt's own find() searches
	// objectName, not id, and blocker-add/blocker-add-submit are given real
	// ids (a <label for> and an e2e selector both need one), so a tree walk
	// is what finds them here.
	template<class T>
	T* find_by_id(Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return dynamic_cast<T*>(&root);
		}
		for(auto* const child: root.children())
		{
			if(child == nullptr)
			{
				continue;
			}
			if(auto* const found = find_by_id<T>(*child, id); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}

	// Every widget carrying a given style class, collected rather than
	// stopping at the first: "how many rows" is itself part of what a couple
	// of these tests check, and a single-match find cannot answer that.
	void collect_by_style_class(Wt::WWidget* widget, const std::string& style_class, std::vector<Wt::WWidget*>& out)
	{
		if(widget->hasStyleClass(style_class))
		{
			out.push_back(widget);
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				collect_by_style_class(container->widget(i), style_class, out);
			}
		}
	}

	Wt::WWidget* find_by_style_class(Wt::WWidget* widget, const std::string& style_class)
	{
		if(widget->hasStyleClass(style_class))
		{
			return widget;
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(widget))
		{
			for(int i = 0; i < container->count(); ++i)
			{
				if(auto* const found = find_by_style_class(container->widget(i), style_class))
				{
					return found;
				}
			}
		}
		return nullptr;
	}

	// The live region's current text -- form_field.cpp's add_live_region
	// gives it no id or object name, only the "form-success" style class and
	// role="status"/aria-live="polite", so that class is the only handle a
	// test outside the widget has on it.
	std::string live_text(Wt::WWidget& root)
	{
		auto* const live = dynamic_cast<Wt::WText*>(find_by_style_class(&root, "form-success"));
		return live == nullptr ? std::string{} : live->text().toUTF8();
	}

	// The alert summary's current text -- add_error_summary's own class,
	// "form-summary", the same handle live_text() above uses for its own
	// region. Every refusal in this widget lands HERE now, not in
	// live_text()'s polite region -- see perform_add_blocker's own comment
	// on why that changed.
	std::string summary_text(Wt::WWidget& root)
	{
		auto* const summary = dynamic_cast<Wt::WText*>(find_by_style_class(&root, "form-summary"));
		return summary == nullptr ? std::string{} : summary->text().toUTF8();
	}

	// The picker's own field-error text, by the id add_form_field always
	// derives from the control's id ("blocker-add-error") -- the element
	// that did not exist at all before this fix, because the picker used to
	// bypass add_form_field entirely.
	std::string blocker_field_error_text(Wt::WWidget& root)
	{
		auto* const error = find_by_id<Wt::WText>(root, "blocker-add-error");
		return error == nullptr ? std::string{} : error->text().toUTF8();
	}
} // namespace

// ── The fieldset's list ─────────────────────────────────────────────────────

TEST_CASE("the fieldset lists every link, satisfied ones included", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-list"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked  = db.create_task(minimal_task("Wire the drivetrain"), 1);
	const auto finished = db.create_task(minimal_task("Print the bracket"), 1);
	const auto pending  = db.create_task(minimal_task("Machine the plate"), 1);

	REQUIRE(db.add_blocker(blocked, finished, 1).has_value());
	REQUIRE(db.add_blocker(blocked, pending, 1).has_value());

	const auto now = db.find_task(finished).value();
	REQUIRE(db.move_task(finished, tasks::status::done, 0, now.version, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	std::vector<Wt::WWidget*> rows;
	collect_by_style_class(&editor, "task-editor-blocker", rows);
	CHECK(rows.size() == 2);

	std::vector<Wt::WWidget*> satisfied;
	collect_by_style_class(&editor, "task-editor-blocker-satisfied", satisfied);
	CHECK(satisfied.size() == 1);

	const auto html = render(editor);
	CHECK(html.find("Print the bracket") != std::string::npos);
	CHECK(html.find("Machine the plate") != std::string::npos);
}

TEST_CASE("each blocker shows its status in the side panel, and a finished one is struck through",
          "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-struck"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked  = db.create_task(minimal_task("Vision pipeline tuning"), 1);
	const auto finished = db.create_task(minimal_task("Mount the new camera"), 1);
	auto       wiring   = minimal_task("Wire the hub");
	wiring.status       = tasks::status::in_progress;
	const auto pending  = db.create_task(wiring, 1);
	REQUIRE(db.add_blocker(blocked, finished, 1).has_value());
	REQUIRE(db.add_blocker(blocked, pending, 1).has_value());
	REQUIRE(db.move_task(finished, tasks::status::done, 0, db.find_task(finished)->version, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const side = find_by_style_class(&editor, "task-side");
	REQUIRE(side != nullptr);
	const auto html = render(*side);
	CHECK(html.find("Mount the new camera</s>") != std::string::npos);
	CHECK(html.find("Done") != std::string::npos);
	CHECK(html.find("Wire the hub</s>") == std::string::npos);
	CHECK(html.find("In progress") != std::string::npos);
}

TEST_CASE("the picker offers neither this task nor an existing blocker", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-picker-basic"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked = db.create_task(minimal_task("This task"), 1);
	const auto linked  = db.create_task(minimal_task("Already linked"), 1);
	const auto offered = db.create_task(minimal_task("Not yet linked"), 1);

	REQUIRE(db.add_blocker(blocked, linked, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
	REQUIRE(picker != nullptr);
	REQUIRE(picker->count() == 1);
	CHECK(picker->itemText(0).toUTF8() == "Not yet linked");
	(void)offered;
}

TEST_CASE("the picker offers neither a Done task nor an archived one", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-picker-status"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked  = db.create_task(minimal_task("This task"), 1);
	const auto done     = db.create_task(minimal_task("Finished already"), 1);
	const auto archived = db.create_task(minimal_task("Archived already"), 1);
	const auto eligible = db.create_task(minimal_task("Still open"), 1);

	const auto done_now = db.find_task(done).value();
	REQUIRE(db.move_task(done, tasks::status::done, 0, done_now.version, 1).has_value());

	const auto archived_now = db.find_task(archived).value();
	REQUIRE(db.archive_task(archived, archived_now.version, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
	REQUIRE(picker != nullptr);
	REQUIRE(picker->count() == 1);
	CHECK(picker->itemText(0).toUTF8() == "Still open");
	(void)eligible;
}

// ── Add and Remove write immediately ────────────────────────────────────────

TEST_CASE("adding a blocker through the control writes the link", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-add"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked   = db.create_task(minimal_task("This task"), 1);
	const auto candidate = db.create_task(minimal_task("Candidate blocker"), 1);

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
	REQUIRE(picker != nullptr);
	REQUIRE(picker->count() == 1);
	picker->setCurrentIndex(0);

	auto* const submit = find_by_id<Wt::WPushButton>(editor, "blocker-add-submit");
	REQUIRE(submit != nullptr);
	submit->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.blockers_of(blocked).size() == 1);

	std::vector<Wt::WWidget*> rows;
	collect_by_style_class(&editor, "task-editor-blocker", rows);
	CHECK(rows.size() == 1);
	CHECK(render(editor).find("Candidate blocker") != std::string::npos);
	(void)candidate;
}

TEST_CASE("a cycle refusal reaches the summary and the field, and writes nothing", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-cycle"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto first  = db.create_task(minimal_task("First"), 1);
	const auto second = db.create_task(minimal_task("Second"), 1);

	// First already blocks Second: add_blocker(blocked=second, blocker=first).
	REQUIRE(db.add_blocker(second, first, 1).has_value());

	// Opening the editor on First (the existing blocker) and trying to add
	// Second (the task it already blocks) as ANOTHER blocker of First would
	// make the two block each other -- exactly the cycle add_blocker's own
	// graph walk exists to catch, and the one refusal the picker cannot
	// preempt without walking that same graph itself.
	tasks::task_editor editor{db,
	                          first,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
	REQUIRE(picker != nullptr);
	REQUIRE(picker->count() == 1);
	CHECK(picker->itemText(0).toUTF8() == "Second");
	picker->setCurrentIndex(0);

	auto* const submit = find_by_id<Wt::WPushButton>(editor, "blocker-add-submit");
	REQUIRE(submit != nullptr);
	submit->clicked().emit(Wt::WMouseEvent{});

	// Both halves of the design spec: the alert summary (shown and
	// focused, the same as every other refusal in this widget, carrying
	// the same generic "check the field" text save()'s own field
	// refusals use) AND a field-level error under the picker naming the
	// actual mistake -- only the summary half shipped before this fix.
	CHECK(summary_text(editor).find("could not be added") != std::string::npos);
	CHECK(blocker_field_error_text(editor).find("block each other") != std::string::npos);
	CHECK(live_text(editor).empty());
	CHECK(db.blockers_of(first).empty());
}

TEST_CASE("removing a blocker through the control clears the link", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-remove"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked = db.create_task(minimal_task("This task"), 1);
	const auto blocker = db.create_task(minimal_task("A blocker"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const remove =
	  dynamic_cast<Wt::WPushButton*>(editor.find("task-editor-blocker-remove-" + std::to_string(blocker)));
	REQUIRE(remove != nullptr);
	remove->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.blockers_of(blocked).empty());
}

// ── The freeze and edit_details each take their own controls away ─────────

TEST_CASE("an archived task's controls are all disabled", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-archived"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked = db.create_task(minimal_task("This task"), 1);
	const auto blocker = db.create_task(minimal_task("A blocker"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	const auto now = db.find_task(blocked).value();
	REQUIRE(db.archive_task(blocked, now.version, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
	REQUIRE(picker != nullptr);
	CHECK_FALSE(picker->isEnabled());

	auto* const submit = find_by_id<Wt::WPushButton>(editor, "blocker-add-submit");
	REQUIRE(submit != nullptr);
	CHECK_FALSE(submit->isEnabled());

	auto* const remove =
	  dynamic_cast<Wt::WPushButton*>(editor.find("task-editor-blocker-remove-" + std::to_string(blocker)));
	REQUIRE(remove != nullptr);
	CHECK_FALSE(remove->isEnabled());
}

TEST_CASE("a member without edit_details gets no controls", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-readonly"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked = db.create_task(minimal_task("This task"), 1);
	const auto blocker = db.create_task(minimal_task("A blocker"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	auto settings                      = db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          9,
	                          users};

	// The list is information: the row, its title and its state still
	// render for a member who cannot act on it. Checked by STYLE CLASS, not
	// by the title text alone -- the task history panel also names this
	// blocker (a "blocker_added" event on the blocked task), so a plain text
	// search would pass even if the fieldset itself never rendered.
	std::vector<Wt::WWidget*> rows;
	collect_by_style_class(&editor, "task-editor-blocker", rows);
	REQUIRE(rows.size() == 1);
	CHECK(render(*rows.front()).find("A blocker") != std::string::npos);

	CHECK(find_by_id<Wt::WComboBox>(editor, "blocker-add") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(editor, "blocker-add-submit") == nullptr);
	CHECK(editor.find("task-editor-blocker-remove-" + std::to_string(blocker)) == nullptr);
}

// ── Write-time re-derivation: a permission snapshot from render time is not
// authority, exactly as save() and toggle_archive() already refuse to trust
// theirs ────────────────────────────────────────────────────────────────────

TEST_CASE("adding a blocker is refused if edit_details is revoked after the form was rendered",
          "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-add-revoked"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked   = db.create_task(minimal_task("This task"), 1);
	const auto candidate = db.create_task(minimal_task("Candidate blocker"), 1);

	// Built while edit_details is still allowed -- the controls exist and
	// are enabled.
	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          9,
	                          users};

	auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
	REQUIRE(picker != nullptr);
	REQUIRE(picker->count() == 1);
	picker->setCurrentIndex(0);

	auto* const submit = find_by_id<Wt::WPushButton>(editor, "blocker-add-submit");
	REQUIRE(submit != nullptr);

	// Revoked AFTER the form rendered, BEFORE the click -- this widget does
	// not re-render on a settings change, so the picker and button stay
	// exactly as built. Only a fresh permission check at the moment of the
	// click, not the m_permissions snapshot the constructor captured, can
	// catch this.
	auto settings                      = db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	submit->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.blockers_of(blocked).empty());
	CHECK(summary_text(editor).find("no longer permitted") != std::string::npos);

	// And the controls are GONE, not merely refused. The refusal adopts the
	// fresh permissions before rebuilding the section, so what comes back is
	// what a viewer without edit_details would have been given in the first
	// place. Left rebuilt against the stale snapshot, both of these would
	// still be on screen and enabled, advertising an act that now earns
	// nothing but this same message on every click.
	CHECK(find_by_id<Wt::WComboBox>(editor, "blocker-add") == nullptr);
	CHECK(find_by_id<Wt::WPushButton>(editor, "blocker-add-submit") == nullptr);
	(void)candidate;
}

TEST_CASE("removing a blocker is refused if edit_details is revoked after the form was rendered",
          "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-remove-revoked"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked = db.create_task(minimal_task("This task"), 1);
	const auto blocker = db.create_task(minimal_task("A blocker"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          9,
	                          users};

	auto* const remove =
	  dynamic_cast<Wt::WPushButton*>(editor.find("task-editor-blocker-remove-" + std::to_string(blocker)));
	REQUIRE(remove != nullptr);

	auto settings                      = db.settings();
	settings.allow_member_edit_details = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	remove->clicked().emit(Wt::WMouseEvent{});

	CHECK(db.blockers_of(blocked).size() == 1);
	CHECK(summary_text(editor).find("no longer permitted") != std::string::npos);

	// The row survives -- the list is information and a viewer without
	// edit_details still sees what blocks this task -- but its Remove button
	// does not. That split is the point: rebuilding against the fresh
	// permissions renders exactly what a read-only viewer gets, rather than
	// leaving a button that now does nothing but refuse.
	std::vector<Wt::WWidget*> rows;
	collect_by_style_class(&editor, "task-editor-blocker", rows);
	CHECK(rows.size() == 1);
	CHECK(editor.find("task-editor-blocker-remove-" + std::to_string(blocker)) == nullptr);
}

TEST_CASE("the header's blocker mark follows an add and a remove", "[blockers_section]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-header-mark"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked = db.create_task(minimal_task("This task"), 1);
	const auto one     = db.create_task(minimal_task("First candidate"), 1);
	const auto two     = db.create_task(minimal_task("Second candidate"), 1);
	// A task this one holds up, so the other mark exists to be kept.
	const auto later = db.create_task(minimal_task("Later task"), 1);
	REQUIRE(db.add_blocker(later, blocked, 1).has_value());

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	std::vector<Wt::WWidget*> marks;
	collect_by_style_class(&editor, "task-blocked-mark", marks);
	CHECK(marks.empty());
	CHECK(render(editor).find("Holding up 1 task") != std::string::npos);

	const auto add_first_candidate = [&] {
		auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
		REQUIRE(picker != nullptr);
		picker->setCurrentIndex(0);
		auto* const submit = find_by_id<Wt::WPushButton>(editor, "blocker-add-submit");
		REQUIRE(submit != nullptr);
		submit->clicked().emit(Wt::WMouseEvent{});
	};

	add_first_candidate();
	CHECK(render(editor).find("1 blocker") != std::string::npos);
	add_first_candidate();
	CHECK(render(editor).find("2 blockers") != std::string::npos);
	CHECK(render(editor).find("Holding up 1 task") != std::string::npos);

	auto* const remove =
	  dynamic_cast<Wt::WPushButton*>(editor.find("task-editor-blocker-remove-" + std::to_string(one)));
	REQUIRE(remove != nullptr);
	remove->clicked().emit(Wt::WMouseEvent{});
	CHECK(render(editor).find("2 blockers") == std::string::npos);
	CHECK(render(editor).find("1 blocker") != std::string::npos);

	auto* const remove_two =
	  dynamic_cast<Wt::WPushButton*>(editor.find("task-editor-blocker-remove-" + std::to_string(two)));
	REQUIRE(remove_two != nullptr);
	remove_two->clicked().emit(Wt::WMouseEvent{});
	collect_by_style_class(&editor, "task-blocked-mark", marks);
	CHECK(marks.empty());
}

TEST_CASE("adding and removing a blocker show in the Activity without a reload", "[blockers][activity]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"blockers-activity"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto blocked   = db.create_task(minimal_task("This task"), 1);
	const auto candidate = db.create_task(minimal_task("Order swerve module bearings"), 1);

	tasks::task_editor editor{db,
	                          blocked,
	                          tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                          auth::capabilities_for(auth::role::coach),
	                          fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          1,
	                          users};

	auto* const picker = find_by_id<Wt::WComboBox>(editor, "blocker-add");
	REQUIRE(picker != nullptr);
	picker->setCurrentIndex(0);
	find_by_id<Wt::WPushButton>(editor, "blocker-add-submit")->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(db.blockers_of(blocked).size() == 1);
	CHECK(render(*editor.activity_host()).find("added blocker Order swerve module bearings") != std::string::npos);

	auto* const remove =
	  dynamic_cast<Wt::WPushButton*>(editor.find("task-editor-blocker-remove-" + std::to_string(candidate)));
	REQUIRE(remove != nullptr);
	remove->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(db.blockers_of(blocked).empty());
	CHECK(render(*editor.activity_host()).find("removed blocker Order swerve module bearings") != std::string::npos);
}
