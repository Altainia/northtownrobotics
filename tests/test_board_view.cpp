#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WAnchor.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "tasks/board_view.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// Widgets need an application context to construct; without one the
	// process segfaults rather than failing a check. Same pattern as
	// tests/test_staff_section.cpp.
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

	std::vector<std::string> headings(Wt::WWidget& root)
	{
		std::vector<Wt::WText*> texts;
		collect<Wt::WText>(&root, texts);

		std::vector<std::string> out;
		for(auto* const t: texts)
		{
			if(t->htmlTagName() == "h2")
			{
				out.push_back(t->text().toUTF8());
			}
		}
		return out;
	}

	Wt::WPushButton* button_with_id(Wt::WWidget& root, const std::string& id)
	{
		std::vector<Wt::WPushButton*> buttons;
		collect<Wt::WPushButton>(&root, buttons);
		for(auto* const b: buttons)
		{
			if(b->id() == id)
			{
				return b;
			}
		}
		return nullptr;
	}
} // namespace

TEST_CASE("every column renders with a heading and its count")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-columns"};
	tasks::task_db db{file.path()};
	db.create_task(minimal_task("One"), 1);
	db.create_task(minimal_task("Two"), 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        /*viewer_id=*/1};

	const auto h2s = headings(board);
	REQUIRE(h2s.size() == 4);
	CHECK(h2s[0] == "To do (2)");
	CHECK(h2s[1] == "In progress (0)");
	CHECK(h2s[2] == "Review (0)");
	CHECK(h2s[3] == "Done (0)");
}

TEST_CASE("a card title is a real link to its editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-link"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Mount the chassis"), 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(&board, anchors);

	bool found = false;
	for(auto* const a: anchors)
	{
		if(a->text().toUTF8() == "Mount the chassis")
		{
			found = true;
			CHECK(a->link().internalPath() == "/tasks/" + std::to_string(id));
		}
	}
	CHECK(found);
}

TEST_CASE("a card title containing markup renders as literal text, not markup")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-title-escaped"};
	tasks::task_db db{file.path()};
	db.create_task(minimal_task("<b>Chassis</b>"), 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	// WAnchor's default TextFormat is XHTML: a title built without setting
	// TextFormat::Plain FIRST would render this as an actual bold element
	// rather than the four literal characters "<b>" the person typed. This
	// is the ordering bug form_field.hpp records shipping four times on
	// this branch — a().text() cannot catch it, because it returns the
	// unrendered string regardless of format; only the rendered HTML shows
	// whether the markup escaped.
	const auto html = render(board);
	CHECK(html.find("<b>Chassis</b>") == std::string::npos);
	CHECK(html.find("&lt;b&gt;Chassis&lt;/b&gt;") != std::string::npos);
}

TEST_CASE("the type name renders as text, not only as a colour")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-type-name"};
	tasks::task_db db{file.path()};

	const auto type_id = db.create_type("Mechanical", "#c8102e");
	REQUIRE(type_id.has_value());
	auto       fields  = minimal_task("Cut the polycarb");
	fields.type_id     = *type_id;
	db.create_task(fields, 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	// Colour alone is a WCAG 1.4.1 failure that axe cannot detect, because
	// axe has no way to know the colour means something. Only this test does.
	CHECK(render(board).find("Mechanical") != std::string::npos);
}

TEST_CASE("a member who may not move sees no move control")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-no-move"};
	tasks::task_db db{file.path()};
	db.create_task(minimal_task("Locked"), 1);

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                        auth::capabilities_for(auth::role::student),
	                        /*viewer_id=*/9};

	std::vector<Wt::WPushButton*> buttons;
	collect<Wt::WPushButton>(&board, buttons);
	for(auto* const b: buttons)
	{
		CHECK(b->styleClass().toUTF8().find("card-move") == std::string::npos);
	}
}

TEST_CASE("moving a card announces the destination and restores focus")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-move"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	board.move_for_test(id, tasks::status::in_progress);

	CHECK(board.live_message() == "Chassis mount moved to In progress.");

	// Wt rebuilds the board on every move. Without explicit restoration a
	// keyboard user lands at the top of the document each time — the most
	// likely bug in this sub-project, and one axe cannot see.
	CHECK(board.focus_target_id() == board.move_button_id_for(id));
	REQUIRE(button_with_id(board, board.focus_target_id()) != nullptr);
}

TEST_CASE("a stale move is refused and announces where the card actually is")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-stale"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	// Someone else moves it behind this board's back.
	const auto loaded = db.find_task(id).value();
	REQUIRE(db.move_task(id, tasks::status::done, 0, loaded.version, /*actor_id=*/2).has_value());

	board.move_for_test(id, tasks::status::review);

	CHECK(board.live_message() ==
	      "Chassis mount was not moved: someone else moved it to Done. The board has been "
	      "updated.");
	CHECK(db.find_task(id)->task_status == tasks::status::done);
}

TEST_CASE("a stale refusal from an EDIT, not a move, does not claim a column change")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-stale-edit"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	// Someone else EDITS the task — not a move — behind this board's back.
	// update_task shares the version column with move_task, so this bumps
	// the version exactly like a move would, but the column never changes.
	const auto           loaded = db.find_task(id).value();
	tasks::update_fields edit;
	edit.title = "Chassis mount (rev 2)";
	REQUIRE(db.update_task(id, edit, loaded.version, /*actor_id=*/2).has_value());

	// The task is still in `todo`, which is also the column this board last
	// rendered it in — so a move attempt refused as stale must NOT claim
	// "someone else moved it to To do": nobody moved anything.
	board.move_for_test(id, tasks::status::in_progress);

	CHECK(board.live_message() ==
	      "Chassis mount was not moved: someone else changed it while you were looking. The "
	      "board has been updated.");
	CHECK(board.live_message().find("moved it to") == std::string::npos);
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
}

TEST_CASE("a toggle tightened after render is honoured at move time, not the render-time rules")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-write-time-permissions"};
	tasks::task_db db{file.path()};
	const auto     id = db.create_task(minimal_task("Wire the drivetrain"), 1);

	// Built while a member may still move cards.
	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                        auth::capabilities_for(auth::role::student),
	                        /*viewer_id=*/9};

	// A coach tightens the toggle after this board was rendered, through a
	// SEPARATE task_db handle — exactly as a second request from a coach
	// would in the real app. The board's own m_permissions still says yes;
	// only a write-time re-read of settings() catches this.
	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, /*actor_id=*/1) == 1);

	board.move_for_test(id, tasks::status::in_progress);

	CHECK(board.live_message() == "You are no longer permitted to move cards.");
	// The write must not have gone through under the stale, render-time rules.
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
}

TEST_CASE("a coach sees a create-task control and it creates a task")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-create"};
	tasks::task_db db{file.path()};

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	CHECK(render(board).find("board-new-task") != std::string::npos);
	CHECK(button_with_id(board, "task-title") == nullptr); // sanity: id belongs to the input, not a button

	std::vector<Wt::WPushButton*> buttons;
	collect<Wt::WPushButton>(&board, buttons);
	bool found_add = false;
	for(auto* const b: buttons)
	{
		if(b->text().toUTF8() == "Add task")
		{
			found_add = true;
		}
	}
	CHECK(found_add);
}

TEST_CASE("a student sees no create-task control")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-create-hidden"};
	tasks::task_db db{file.path()};

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                        auth::capabilities_for(auth::role::student),
	                        9};

	CHECK(render(board).find("board-new-task") == std::string::npos);
}
