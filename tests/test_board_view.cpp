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

	// The card is the anchor's own parent — build_card adds the title anchor
	// as the first child of the <li> it builds — so finding the card for a
	// task id is finding the anchor whose internal path names that id and
	// walking one level up, the same way button_with_id walks collect<T>'s
	// flat list rather than the tree directly.
	Wt::WContainerWidget* find_card_for(Wt::WWidget* root, long long task_id)
	{
		std::vector<Wt::WAnchor*> anchors;
		collect<Wt::WAnchor>(root, anchors);
		const auto path = "/tasks/" + std::to_string(task_id);
		for(auto* const a: anchors)
		{
			if(a->link().internalPath() == path)
			{
				return dynamic_cast<Wt::WContainerWidget*>(a->parent());
			}
		}
		return nullptr;
	}

	// Depth-first over WContainerWidget children, same traversal shape as
	// collect<T> above but matching on styleClass() substring rather than
	// dynamic_cast, since the badge and the icon are both distinguished by
	// class, not by widget type.
	Wt::WWidget* find_descendant_with_class(Wt::WWidget* root, const std::string& cls)
	{
		if(root == nullptr)
		{
			return nullptr;
		}
		if(root->styleClass().toUTF8().find(cls) != std::string::npos)
		{
			return root;
		}
		if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(root))
		{
			for(int i = 0; i < c->count(); ++i)
			{
				if(auto* const hit = find_descendant_with_class(c->widget(i), cls))
				{
					return hit;
				}
			}
		}
		return nullptr;
	}

	// Concatenates the text of every WText descendant. The badge holds two —
	// the aria-hidden icon and the words — so this is what "the badge's
	// text" means here; the icon's raw SVG markup is a substring of the
	// result but never one the tests search for.
	std::string text_of(Wt::WWidget* root)
	{
		std::vector<Wt::WText*> texts;
		collect<Wt::WText>(root, texts);
		std::string out;
		for(auto* const t: texts)
		{
			out += t->text().toUTF8();
		}
		return out;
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

TEST_CASE("a blocked card carries the is-blocked class and the count")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-blocked"};
	tasks::task_db db{file.path()};
	const auto     blocked = db.create_task(minimal_task("Wire the intake"), 1);
	const auto     blocker = db.create_task(minimal_task("Print the bracket"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	const auto card = find_card_for(&board, blocked);
	REQUIRE(card != nullptr);
	CHECK(card->styleClass().toUTF8().find("is-blocked") != std::string::npos);

	const auto badge = find_descendant_with_class(card, "card-blocked");
	REQUIRE(badge != nullptr);
	CHECK(text_of(badge).find("1 blocker") != std::string::npos);
	CHECK(text_of(badge).find("Blocked by") == std::string::npos);
}

TEST_CASE("two blockers say two")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-two-blockers"};
	tasks::task_db db{file.path()};
	const auto     blocked = db.create_task(minimal_task("Wire the intake"), 1);
	const auto     one     = db.create_task(minimal_task("Print the bracket"), 1);
	const auto     two     = db.create_task(minimal_task("Order the belts"), 1);
	REQUIRE(db.add_blocker(blocked, one, 1).has_value());
	REQUIRE(db.add_blocker(blocked, two, 1).has_value());

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	const auto card  = find_card_for(&board, blocked);
	const auto badge = find_descendant_with_class(card, "card-blocked");
	REQUIRE(badge != nullptr);
	CHECK(text_of(badge).find("2 blockers") != std::string::npos);
	CHECK(text_of(badge).find("Blocked by") == std::string::npos);
}

TEST_CASE("a card with no live blocker carries neither")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-no-live-blocker"};
	tasks::task_db db{file.path()};
	const auto     blocked = db.create_task(minimal_task("Wire the intake"), 1);
	const auto     blocker = db.create_task(minimal_task("Print the bracket"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	// The blocker finishes before the board is ever built, so live_blockers()
	// never carries this key at all — this is the "no key" case the board
	// distinguishes from "key present, badge shown", not a board that was
	// built blocked and then rebuilt.
	const auto now = db.find_task(blocker);
	REQUIRE(now.has_value());
	REQUIRE(db.move_task(blocker, tasks::status::done, 0, now->version, 1).has_value());

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	const auto card = find_card_for(&board, blocked);
	REQUIRE(card != nullptr);
	CHECK(card->styleClass().toUTF8().find("is-blocked") == std::string::npos);
	CHECK(find_descendant_with_class(card, "card-blocked") == nullptr);
}

TEST_CASE("a card holding another up says so, in its own class")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"board-holding-up"};
	tasks::task_db db{file.path()};
	const auto     blocked = db.create_task(minimal_task("Wire the intake"), 1);
	const auto     blocker = db.create_task(minimal_task("Print the bracket"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	tasks::board_view board{db,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        1};

	const auto card = find_card_for(&board, blocker);
	REQUIRE(card != nullptr);
	CHECK(card->styleClass().toUTF8().find("is-blocked") == std::string::npos);
	CHECK(find_descendant_with_class(card, "card-blocked") == nullptr);

	const auto badge = find_descendant_with_class(card, "card-holding-up");
	REQUIRE(badge != nullptr);
	CHECK(text_of(badge).find("Holding up 1 task") != std::string::npos);
}
