#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WAnchor.h>
#include <Wt/WComboBox.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WStringStream.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/board_view.hpp"
#include "tasks/new_task_form.hpp"
#include "tasks/task_editor.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/status_region.hpp"
#include "actor_check_fixture.hpp"
#include "tasks_test_fixture.hpp"
#include "toast_capture.hpp"

namespace
{
	// What the board said last, as a person meets it: a refusal in its
	// summary (status_region::alert, shown in place), else the toast area's
	// live region (a confirmation, status_region::announce), raw: the repeat
	// mark included.
	std::string board_says(tasks::board_view& board)
	{
		if(auto* const summary = dynamic_cast<Wt::WText*>(board.findById("board-summary"));
		   summary != nullptr && !summary->isHidden())
		{
			return summary->text().toUTF8();
		}
		auto* const app = Wt::WApplication::instance();
		if(auto* const area = dynamic_cast<ui::toast_area*>(app->findWidget("toasts")))
		{
			return area->said();
		}
		return {};
	}
} // namespace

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
			// The columns' headings; the popups' own are not (the New task
			// popup's and the confirmation popup's, and each one's close
			// question, "Discard what you've entered?").
			const auto id = t->id();
			if(t->htmlTagName() == "h2" && id != "board-dialog-title" && id != "board-dialog-confirm-q" &&
			   id != "board-confirm-title" && id != "board-confirm-confirm-q")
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
			// The title is a page link (a bookmark URL) since the board's
			// links stopped carrying this tab's session.
			const bool names_it = a->link().internalPath() == path ||
			                      (a->link().type() == Wt::LinkType::Url && a->hasStyleClass("card-title") &&
			                       a->link().url() == Wt::WApplication::instance()->bookmarkUrl(path));
			if(names_it)
			{
				// Up to the <li>: the title sits in the card's head row.
				for(auto* w = a->parent(); w != nullptr; w = w->parent())
				{
					if(w->hasStyleClass("board-card"))
					{
						return dynamic_cast<Wt::WContainerWidget*>(w);
					}
				}
				return nullptr;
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
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-columns"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	db.create_task(minimal_task("One"), 1);
	db.create_task(minimal_task("Two"), 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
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
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-link"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Mount the chassis"), 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(&board, anchors);

	bool found = false;
	for(auto* const a: anchors)
	{
		if(a->text().toUTF8() == "Mount the chassis")
		{
			found = true;
			// A page link, so a card opened in a new tab is never refused
			// for carrying this tab's ?wtd= session id.
			CHECK(a->link().type() == Wt::LinkType::Url);
			CHECK(a->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(id)));
		}
	}
	CHECK(found);
}

TEST_CASE("a card title containing markup renders as literal text, not markup")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-title-escaped"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	db.create_task(minimal_task("<b>Chassis</b>"), 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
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
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-type-name"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto type_id = db.create_type("Mechanical", "#c8102e");
	REQUIRE(type_id.has_value());
	auto fields    = minimal_task("Cut the polycarb");
	fields.type_id = *type_id;
	db.create_task(fields, 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	// Colour alone is a WCAG 1.4.1 failure that axe cannot detect, because
	// axe has no way to know the colour means something. Only this test does.
	CHECK(render(board).find("Mechanical") != std::string::npos);
}

TEST_CASE("a member who may not move sees no move control")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-no-move"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	db.create_task(minimal_task("Locked"), 1);

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                        auth::capabilities_for(auth::role::student),
	                        fixed_actor(auth::capabilities_for(auth::role::student)),
	                        /*viewer_id=*/9};

	std::vector<Wt::WPushButton*> buttons;
	collect<Wt::WPushButton>(&board, buttons);
	// No "⋯": no button is named "Move <title>", and the board's only menu
	// items are its move menus' destinations.
	for(auto* const b: buttons)
	{
		CHECK(b->text().toUTF8().find(">Move ") == std::string::npos);
		CHECK_FALSE(b->hasStyleClass("menu-item"));
	}
}

TEST_CASE("moving a card announces the destination and restores focus")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-move"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.move_for_test(id, tasks::status::in_progress);

	CHECK(board_says(board) == "Chassis mount moved to In progress.");

	// Wt rebuilds the board on every move. Without explicit restoration a
	// keyboard user lands at the top of the document each time — the most
	// likely bug in this sub-project, and one axe cannot see.
	CHECK(board.focus_target_id() == board.move_button_id_for(id));
	REQUIRE(button_with_id(board, board.focus_target_id()) != nullptr);
}

// The board's announcements go through ui's status_region, whose announce()
// makes a repeat of the same words a change the browser sends: text set to
// what it already holds sends nothing, so a screen reader heard the first
// "Chassis mount moved to In progress." and never the second, identical one
// (two cards with one title, moved one after the other).
TEST_CASE("an identical second move is announced again")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-move-twice"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     first  = db.create_task(minimal_task("Chassis mount"), 1);
	const auto     second = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.move_for_test(first, tasks::status::in_progress);
	const auto once = board_says(board);
	CHECK(once == "Chassis mount moved to In progress.");

	board.move_for_test(second, tasks::status::in_progress);
	const auto twice = board_says(board);
	CHECK(twice != once);
	CHECK(twice.starts_with(once));
	CHECK(twice.substr(once.size()) == "\u00a0");
	CHECK(db.find_task(second)->task_status == tasks::status::in_progress);
}

TEST_CASE("a stale move is refused and announces where the card actually is")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-stale"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	// Someone else moves it behind this board's back.
	const auto loaded = db.find_task(id).value();
	REQUIRE(db.move_task(id, tasks::status::done, 0, loaded.version, /*actor_id=*/2).has_value());

	board.move_for_test(id, tasks::status::review);

	CHECK(board_says(board) == "Chassis mount was not moved: someone else moved it to Done. The board has been "
	                           "updated.");
	CHECK(db.find_task(id)->task_status == tasks::status::done);
}

TEST_CASE("a review task moved on the board is refused: it moves with its draft")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-review-locked"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto made = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(made.has_value());

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.move_for_test(made->id, tasks::status::done);
	CHECK(board_says(board) == "This review moves with its draft.");
	CHECK(db.find_task(made->id)->task_status == tasks::status::review);

	board.drop_for_test(std::to_string(made->id), "in_progress");
	CHECK(board_says(board).starts_with("This review moves with its draft."));
	CHECK(db.find_task(made->id)->task_status == tasks::status::review);
}

TEST_CASE("a review task's card is marked locked and offers no moves")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-review-card"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	db.create_task(minimal_task("Ordinary work"), 1);
	const auto made = db.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(made.has_value());

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	const auto        html = render(board);
	INFO(html);
	// The review's card says it is locked, for board_drag.js and the eye.
	const auto card = html.find("data-task-id=\"" + std::to_string(made->id) + "\"");
	REQUIRE(card != std::string::npos);
	const auto open = html.rfind('<', card);
	const auto tag  = html.substr(open, html.find('>', card) - open);
	CHECK(tag.find("data-locked=\"review\"") != std::string::npos);
	// Exactly one card offers a move: the ordinary one.
	std::size_t slots = 0;
	for(auto at = html.find("card-move-slot"); at != std::string::npos; at = html.find("card-move-slot", at + 1))
	{
		++slots;
	}
	CHECK(slots == 1);
	CHECK(html.find("Move Review: Draft of the FRC page") == std::string::npos);
	CHECK(html.find("Move… Review: Draft of the FRC page") == std::string::npos);
	CHECK(html.find("data-locked=\"review\"") == html.rfind("data-locked="));
}

TEST_CASE("a stale refusal from an EDIT, not a move, does not claim a column change")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-stale-edit"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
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

	CHECK(board_says(board) == "Chassis mount was not moved: someone else changed it while you were looking. The "
	                           "board has been updated.");
	CHECK(board_says(board).find("moved it to") == std::string::npos);
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
}

TEST_CASE("a toggle tightened after render is honoured at move time, not the render-time rules")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-write-time-permissions"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Wire the drivetrain"), 1);

	// Built while a member may still move cards.
	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings()),
	                        auth::capabilities_for(auth::role::student),
	                        fixed_actor(auth::capabilities_for(auth::role::student)),
	                        /*viewer_id=*/9};

	// A coach tightens the toggle after this board was rendered, through a
	// SEPARATE task_db handle — exactly as a second request from a coach
	// would in the real app. The board's own m_permissions still says yes;
	// only a write-time re-read of settings() catches this.
	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, /*actor_id=*/1) == 1);

	board.move_for_test(id, tasks::status::in_progress);

	CHECK(board_says(board) == "You are no longer permitted to move cards.");
	// The write must not have gone through under the stale, render-time rules.
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
}

// ── The layout overhaul's board (goal 1) ────────────────────────────────────

namespace
{
	tasks::permissions coach_permissions(tasks::task_db& db)
	{
		return tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings());
	}

	tasks::permissions student_permissions(tasks::task_db& db)
	{
		return tasks::permissions_for(auth::capabilities_for(auth::role::student), db.settings());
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

	bool has_text(const std::vector<std::string>& texts, const std::string& wanted)
	{
		return std::ranges::find(texts, wanted) != texts.end();
	}

	Wt::WAnchor* anchor_to(Wt::WWidget& root, const std::string& path)
	{
		std::vector<Wt::WAnchor*> anchors;
		collect<Wt::WAnchor>(&root, anchors);
		for(auto* const a: anchors)
		{
			// A page link is a bookmark URL ("tasks/mine", relative to the
			// deployment path), not an internal-path link.
			const auto url = a->link().type() == Wt::LinkType::Url ? a->link().url() : std::string{};
			if(a->link().internalPath() == path ||
			   (!url.empty() && ("/" + url == path || url == path || url.ends_with(path))))
			{
				return a;
			}
		}
		return nullptr;
	}

	Wt::WWidget* widget_with_id(Wt::WWidget* root, const std::string& id)
	{
		if(root == nullptr)
		{
			return nullptr;
		}
		if(root->id() == id)
		{
			return root;
		}
		if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(root))
		{
			for(int i = 0; i < c->count(); ++i)
			{
				if(auto* const hit = widget_with_id(c->widget(i), id))
				{
					return hit;
				}
			}
		}
		return nullptr;
	}

	std::chrono::year_month_day nov(unsigned d)
	{
		return std::chrono::year{2026} / 11 / d;
	}
} // namespace

TEST_CASE("a card's due text: due, overdue, finished, or nothing")
{
	const display::date_format                    us{display::date_order::month_first};
	const std::vector<std::optional<std::string>> nobody;

	tasks::task_entry task;
	task.task_status = tasks::status::in_progress;

	SECTION("no end date says nothing")
	{
		const auto meta = tasks::card_meta_for(task, nov(25), std::nullopt, nobody, us);
		CHECK(meta.due.empty());
		CHECK_FALSE(meta.overdue);
	}
	SECTION("an end date today or later is due")
	{
		task.end_date   = Wt::WDate{2026, 12, 4};
		const auto meta = tasks::card_meta_for(task, nov(25), std::nullopt, nobody, us);
		CHECK(meta.due == "Due Dec 4");
		CHECK_FALSE(meta.overdue);
		task.end_date = Wt::WDate{2026, 11, 25};
		CHECK(tasks::card_meta_for(task, nov(25), std::nullopt, nobody, us).due == "Due Nov 25");
	}
	SECTION("a past end date on an unfinished task is overdue")
	{
		task.end_date   = Wt::WDate{2026, 11, 23};
		const auto meta = tasks::card_meta_for(task, nov(25), std::nullopt, nobody, us);
		CHECK(meta.due == "Overdue · Nov 23");
		CHECK(meta.overdue);
	}
	SECTION("another year names the year")
	{
		task.end_date = Wt::WDate{2027, 1, 8};
		CHECK(tasks::card_meta_for(task, nov(25), std::nullopt, nobody, us).due == "Due Jan 8, 2027");
	}
	SECTION("the reader's order")
	{
		task.end_date = Wt::WDate{2026, 12, 4};
		CHECK(tasks::card_meta_for(task, nov(25), std::nullopt, nobody, {display::date_order::day_first}).due ==
		      "Due 4 Dec");
	}
	SECTION("Done says when it finished, never overdue")
	{
		task.task_status = tasks::status::done;
		task.end_date    = Wt::WDate{2026, 11, 2};
		const auto meta  = tasks::card_meta_for(task, nov(25), nov(18), nobody, us);
		CHECK(meta.due == "Finished Nov 18");
		CHECK_FALSE(meta.overdue);
		CHECK(tasks::card_meta_for(task, nov(25), std::nullopt, nobody, us).due.empty());
	}
}

TEST_CASE("a card shows up to three initials, then +N, and says who in words")
{
	const display::date_format us{display::date_order::month_first};
	tasks::task_entry          task;

	const auto two =
	  tasks::card_meta_for(task, nov(25), std::nullopt, {std::string{"Ava Quill"}, std::string{"Dev Pell"}}, us);
	CHECK(two.initials == std::vector<std::string>{"AQ", "DP"});
	CHECK(two.more == 0);
	CHECK(two.assigned_to == "Assigned to Ava Quill and Dev Pell");

	const auto five =
	  tasks::card_meta_for(task, nov(25), std::nullopt,
	                       {std::string{"Ava Quill"}, std::string{"Dev Pell"}, std::string{"Jun Lark"},
	                        std::string{"Ben Tarrow"}, std::string{"Cy Ode"}},
	                       us);
	CHECK(five.initials == std::vector<std::string>{"AQ", "DP", "JL"});
	CHECK(five.more == 2);
	CHECK(five.assigned_to == "Assigned to Ava Quill, Dev Pell, Jun Lark, Ben Tarrow and Cy Ode");

	// A removed account shows no initials, and the words name it the way
	// every other screen does.
	const auto removed =
	  tasks::card_meta_for(task, nov(25), std::nullopt, {std::nullopt, std::string{"Jun Lark"}}, us);
	CHECK(removed.initials == std::vector<std::string>{"JL"});
	CHECK(removed.more == 0);
	CHECK(removed.assigned_to == "Assigned to a removed member and Jun Lark");

	CHECK(tasks::card_meta_for(task, nov(25), std::nullopt, {}, us).assigned_to.empty());

	// A name with no letter keeps its place with empty initials, which the
	// card draws as the person icon; "(Coach) Rivera" is never "(R".
	const auto odd = tasks::card_meta_for(task, nov(25), std::nullopt,
	                                      {std::string{"\xF0\x9F\x91\x8B"}, std::string{"(Coach) Rivera"}}, us);
	CHECK(odd.initials == std::vector<std::string>{"", "R"});
}

TEST_CASE("the board no longer starts with a form; '+ New task' and each column's '+ Add' open the popup")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-new-controls"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	CHECK(widget_with_id(&board, "task-title") == nullptr); // the dialog is empty until opened
	const auto texts = button_texts(board);
	CHECK(has_text(texts, "+ New task"));
	CHECK(has_text(texts, "+ Add to To do"));
	CHECK(has_text(texts, "+ Add to In progress"));
	CHECK(has_text(texts, "+ Add to Review"));
	CHECK(has_text(texts, "+ Add to Done"));
	CHECK(render(board).find("<dialog") != std::string::npos);
}

TEST_CASE("without JavaScript, '+ New task' and '+ Add' are links to /tasks/new")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-new-links"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	REQUIRE(anchor_to(board, "/tasks/new") != nullptr);
	CHECK(anchor_to(board, "/tasks/new")->text().toUTF8() == "+ New task");
	REQUIRE(anchor_to(board, "/tasks/new/in_progress") != nullptr);
	CHECK(anchor_to(board, "/tasks/new/in_progress")->text().toUTF8() == "+ Add to In progress");
	CHECK(anchor_to(board, "/tasks/new/todo") != nullptr);
}

TEST_CASE("a member who may not create tasks sees no create controls")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-no-create"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        student_permissions(db),
	                        auth::capabilities_for(auth::role::student),
	                        fixed_actor(auth::capabilities_for(auth::role::student)),
	                        9};

	for(const auto& t: button_texts(board))
	{
		CHECK(t.find("+ ") != 0);
	}
	CHECK(anchor_to(board, "/tasks/new") == nullptr);
	// The board's one popup is built for every viewer (a quick look opens
	// in it), but nothing in it is a New task form, and nothing opens one.
	CHECK(render(board).find("board-new-task") == std::string::npos);
	board.open_new_task_for_test(std::nullopt);
	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board.new_task_form_for_test() == nullptr);
}

TEST_CASE("a student holding the task grant sees the create controls")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-task-grant"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto held = auth::capabilities_for(auth::role::student) | auth::to_set(auth::capability::create_tasks);
	tasks::board_view board{db, users, tasks::permissions_for(held, db.settings()), held, fixed_actor(held), 9};

	CHECK(button_with_id(board, "board-new-task") != nullptr);
	CHECK(button_with_id(board, "board-add-todo") != nullptr);
	board.open_new_task_for_test(std::nullopt);
	CHECK(board.dialog_open_for_test());
	CHECK(board.new_task_form_for_test() != nullptr);
}

TEST_CASE("a holder made a parent in another tab is refused at '+ New task', and the board loses the button")
{
	// Review Focus 4: the press re-derives the permissions from what the
	// re-check reads now, never the render's.
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-task-grant-lost"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto granted = auth::capabilities_for(auth::role::student) | auth::to_set(auth::capability::create_tasks);
	auto       now     = granted;
	const ui::actor_check check = [&now] { return std::optional<auth::capability_set>{now}; };
	tasks::board_view     board{db, users, tasks::permissions_for(granted, db.settings()), granted, check, 9};
	REQUIRE(button_with_id(board, "board-new-task") != nullptr);

	now = auth::capabilities_for(auth::role::parent);
	board.open_new_task_for_test(std::nullopt);

	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board.new_task_form_for_test() == nullptr);
	CHECK(board_says(board) == "You are no longer permitted to create tasks.");
	CHECK(button_with_id(board, "board-new-task") == nullptr);
	CHECK(button_with_id(board, "board-add-todo") == nullptr);
	CHECK(render(board).find("+ New task") == std::string::npos);
}

TEST_CASE("a holder whose grant was removed is refused at '+ Add to' too")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-task-grant-removed"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto granted = auth::capabilities_for(auth::role::student) | auth::to_set(auth::capability::create_tasks);
	auto       now     = granted;
	const ui::actor_check check = [&now] { return std::optional<auth::capability_set>{now}; };
	tasks::board_view     board{db, users, tasks::permissions_for(granted, db.settings()), granted, check, 9};

	now = auth::capabilities_for(auth::role::student);
	board.open_new_task_for_test(tasks::status::review);

	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board_says(board) == "You are no longer permitted to create tasks.");
	CHECK(button_with_id(board, "board-add-review") == nullptr);
	CHECK(button_with_id(board, "board-new-task") == nullptr);
}

TEST_CASE("a card carries its type chip, due text, marks and initials, and says who in words")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-card-meta"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto ava = users.create_user("ava", "Ava Quill", auth::role::student, auth::actor::system());
	const auto dev = users.create_user("dev", "Dev Pell", auth::role::student, auth::actor::system());
	REQUIRE(ava.has_value());
	REQUIRE(dev.has_value());

	const auto type_id = db.create_type("Mechanical", "#c8102e");
	REQUIRE(type_id.has_value());
	auto fields         = minimal_task("Practice field netting");
	fields.type_id      = *type_id;
	fields.end_date     = Wt::WDate{2026, 11, 23};
	fields.assignee_ids = {ava->user_id, dev->user_id};
	const auto id       = db.create_task(fields, 1);
	const auto blocker  = db.create_task(minimal_task("Order netting"), 1);
	REQUIRE(db.add_blocker(id, blocker, 1).has_value());

	tasks::board_options options;
	options.today = nov(25);
	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1,
	                        options};

	auto* const card = find_card_for(&board, id);
	REQUIRE(card != nullptr);
	const auto text = text_of(card);
	CHECK(text.find("Mechanical") != std::string::npos);
	CHECK(text.find("Overdue · Nov 23") != std::string::npos);
	CHECK(text.find("1 blocker") != std::string::npos);
	CHECK(text.find("AQ") != std::string::npos);
	CHECK(text.find("DP") != std::string::npos);
	CHECK(text.find("Assigned to Ava Quill and Dev Pell") != std::string::npos);
	CHECK(find_descendant_with_class(card, "is-overdue") != nullptr);
	CHECK(find_descendant_with_class(card, "visually-hidden") != nullptr);

	auto* const blocker_card = find_card_for(&board, blocker);
	REQUIRE(blocker_card != nullptr);
	CHECK(text_of(blocker_card).find("Holding up 1 task") != std::string::npos);
}

TEST_CASE("a Done card says when it finished")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-finished"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto id = db.create_task(minimal_task("Wire the drivetrain"), 1);
	REQUIRE(db.move_task(id, tasks::status::done, 0, db.find_task(id)->version, 1).has_value());
	const auto when = db.finished_at().at(id).date();

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	const auto expected =
	  "Finished " + display::short_date(std::chrono::year{when.year()} / when.month() / when.day(),
	                                    {display::date_order::month_first}, false);
	CHECK(text_of(find_card_for(&board, id)).find(expected) != std::string::npos);
}

TEST_CASE("Move is an icon button named for its card")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-move-icon"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	auto* const move = button_with_id(board, board.move_button_id_for(id));
	REQUIRE(move != nullptr);
	CHECK(move->hasStyleClass("icon-button"));
	// The stylesheet and the e2e suite find it as .card-move-slot > button.
	const auto* const slot = dynamic_cast<const Wt::WWebWidget*>(move->parent());
	REQUIRE(slot != nullptr);
	CHECK(slot->hasStyleClass("card-move-slot"));
	CHECK(move->text().toUTF8().find(R"(<span class="visually-hidden">Move Chassis mount</span>)") !=
	      std::string::npos);
	CHECK(move->text().toUTF8().find("<svg") != std::string::npos);
	CHECK(move->attributeValue("aria-expanded") == "false");
}

TEST_CASE("a press outside the open move menu closes it, and opening another card's closes the first")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-move-outside"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     first  = db.create_task(minimal_task("Chassis mount"), 1);
	const auto     second = db.create_task(minimal_task("Intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	auto* const       move_first  = button_with_id(board, board.move_button_id_for(first));
	auto* const       move_second = button_with_id(board, board.move_button_id_for(second));
	REQUIRE(move_first != nullptr);
	REQUIRE(move_second != nullptr);

	CHECK_FALSE(board.move_outside_armed_for_test());
	move_first->clicked().emit(Wt::WMouseEvent{});
	CHECK(board.move_menu_open_for_test(first));
	CHECK(move_first->attributeValue("aria-expanded") == "true");
	CHECK(board.move_outside_armed_for_test());

	// The browser reports a press outside: closed, and nothing still armed.
	board.move_outside_press_for_test().emit();
	CHECK_FALSE(board.move_menu_open_for_test(first));
	CHECK(move_first->attributeValue("aria-expanded") == "false");
	CHECK_FALSE(board.move_outside_armed_for_test());
	// A stale report for a menu already closed is harmless.
	board.move_outside_press_for_test().emit();
	CHECK_FALSE(board.move_menu_open_for_test(first));

	// Opening a second card's menu closes the first, by keyboard too (no
	// press outside reaches the server for an Enter).
	move_first->clicked().emit(Wt::WMouseEvent{});
	move_second->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(board.move_menu_open_for_test(first));
	CHECK(move_first->attributeValue("aria-expanded") == "false");
	CHECK(board.move_menu_open_for_test(second));
	CHECK(move_second->attributeValue("aria-expanded") == "true");

	// Its own button closes it again, and disarms.
	move_second->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(board.move_menu_open_for_test(second));
	CHECK_FALSE(board.move_outside_armed_for_test());
}

TEST_CASE("without JavaScript, a card offers Move… as a link to its task page, never a dead button")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-move-nojs"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	std::vector<Wt::WPushButton*> buttons;
	collect<Wt::WPushButton>(&board, buttons);
	for(auto* const b: buttons)
	{
		CHECK(b->text().toUTF8().find(">Move ") == std::string::npos);
		CHECK_FALSE(b->hasStyleClass("menu-item"));
	}
	CHECK(board.move_button_id_for(id).empty());
	CHECK(find_descendant_with_class(&board, "card-move-menu") == nullptr);

	auto* const card = find_card_for(&board, id);
	REQUIRE(card != nullptr);
	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(card, anchors);
	Wt::WAnchor* move = nullptr;
	for(auto* const a: anchors)
	{
		if(a->hasStyleClass("card-move-link"))
		{
			move = a;
		}
	}
	REQUIRE(move != nullptr);
	CHECK(move->text().toUTF8() == "Move…");
	// The accessible name starts with the visible words (WCAG 2.5.3).
	CHECK(move->attributeValue("aria-label").toUTF8() == "Move… Chassis mount");
	CHECK(move->link().type() == Wt::LinkType::Url);
	CHECK(move->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(id)));
}

TEST_CASE("with JavaScript, a card has the move button and no Move… link")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-move-js"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	CHECK(button_with_id(board, board.move_button_id_for(id)) != nullptr);
	CHECK(find_descendant_with_class(&board, "card-move-link") == nullptr);
}

TEST_CASE("Create closes the popup, adds the card in the chosen column and announces it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-popup-create"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.open_new_task_for_test(tasks::status::review);
	REQUIRE(board.dialog_open_for_test());
	auto* const form = board.new_task_form_for_test();
	REQUIRE(form != nullptr);
	CHECK(form->column_for_test() == tasks::status::review);

	form->set_title_for_test("Practice field netting");
	form->create_for_test(/*open=*/false);

	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board_says(board) == "Created.");
	const auto all = db.list_tasks(false);
	REQUIRE(all.size() == 1);
	CHECK(all.front().title == "Practice field netting");
	CHECK(all.front().task_status == tasks::status::review);
	CHECK(find_card_for(&board, all.front().id) != nullptr);
	CHECK(app.internalPath() != "/tasks/" + std::to_string(all.front().id));
}

TEST_CASE("Create and open opens the new task")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-popup-open"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.open_new_task_for_test(std::nullopt);
	auto* const form = board.new_task_form_for_test();
	REQUIRE(form != nullptr);
	CHECK(form->column_for_test() == tasks::status::todo);
	form->set_title_for_test("Mount the chassis");
	form->create_for_test(/*open=*/true);

	const auto all = db.list_tasks(false);
	REQUIRE(all.size() == 1);
	CHECK(app.internalPath() == "/tasks/" + std::to_string(all.front().id));
}

TEST_CASE("a blank title is refused with the existing message, and the popup stays open")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-popup-blank"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.open_new_task_for_test(std::nullopt);
	auto* const form = board.new_task_form_for_test();
	REQUIRE(form != nullptr);
	form->set_title_for_test("   ");
	form->create_for_test(false);

	CHECK(board.dialog_open_for_test());
	CHECK(form->title_error_for_test() == "Title is required.");
	CHECK(db.list_tasks(false).empty());
}

TEST_CASE("the new-task form saves type, dates and assignees")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-popup-fields"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     ava     = users.create_user("ava", "Ava Quill", auth::role::student, auth::actor::system());
	const auto     type_id = db.create_type("Programming", "#336699");
	REQUIRE(ava.has_value());
	REQUIRE(type_id.has_value());

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_new_task_for_test(tasks::status::in_progress);
	auto* const form = board.new_task_form_for_test();
	REQUIRE(form != nullptr);
	form->set_title_for_test("Vision pipeline");
	form->set_type_for_test(*type_id);
	form->set_dates_for_test("2026-12-01", "2026-12-04");
	form->set_assignee_for_test(ava->user_id, true);
	form->create_for_test(false);

	const auto all = db.list_tasks(false);
	REQUIRE(all.size() == 1);
	CHECK(all.front().type_id == *type_id);
	CHECK(all.front().start_date == Wt::WDate{2026, 12, 1});
	CHECK(all.front().end_date == Wt::WDate{2026, 12, 4});
	CHECK(all.front().assignee_ids == std::vector<long long>{ava->user_id});
	CHECK(all.front().task_status == tasks::status::in_progress);
}

TEST_CASE("an unreadable date is refused, never dropped")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-popup-bad-date"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_new_task_for_test(std::nullopt);
	auto* const form = board.new_task_form_for_test();
	REQUIRE(form != nullptr);
	form->set_title_for_test("Vision pipeline");
	form->set_dates_for_test("someday", "");
	form->create_for_test(false);

	CHECK(board.dialog_open_for_test());
	CHECK(db.list_tasks(false).empty());
}

TEST_CASE("an end date before the start date is refused")
{
	// A reversed task broke the timeline's row (a negative colspan), and
	// "Nov 25 – Nov 20" means nothing to anyone (review #19).
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-popup-reversed-dates"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_new_task_for_test(std::nullopt);
	auto* const form = board.new_task_form_for_test();
	REQUIRE(form != nullptr);
	form->set_title_for_test("Vision pipeline");
	form->set_dates_for_test("2026-11-25", "2026-11-20");
	form->create_for_test(false);

	CHECK(board.dialog_open_for_test());
	CHECK(db.list_tasks(false).empty());

	// The same day for both is a one-day task, and fine.
	form->set_dates_for_test("2026-11-25", "2026-11-25");
	form->create_for_test(false);
	CHECK(db.list_tasks(false).size() == 1);
}

TEST_CASE("the page form: Create stays on the page, empties the title and says Created.")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"new-task-page"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	Wt::WContainerWidget host;
	status_region        status;
	status.attach(&host, "new-task-summary");
	auto* const form = host.addNew<tasks::new_task_form>(
	  tasks::new_task_context{.db           = db,
	                          .users        = users,
	                          .capabilities = auth::capabilities_for(auth::role::coach),
	                          .check        = fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          .viewer_id    = 1},
	  tasks::status::done, tasks::new_task_mode::page, status, tasks::new_task_form::created_fn{});

	const auto texts = button_texts(host);
	CHECK(has_text(texts, "Create"));
	CHECK(has_text(texts, "Create and open"));

	form->set_title_for_test("Bag the bumpers");
	form->create_for_test(false);

	const auto all = db.list_tasks(false);
	REQUIRE(all.size() == 1);
	CHECK(all.front().task_status == tasks::status::done);
	CHECK(form->title_for_test().empty());
	CHECK(test_support::toast_said() == "Created.");
}

TEST_CASE("the form refuses once its viewer may no longer create tasks")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"new-task-refused"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	Wt::WContainerWidget host;
	status_region        status;
	status.attach(&host, "new-task-summary");
	// Built for a student: the route never builds this, but a session's
	// role can drop between render and press.
	auto* const form = host.addNew<tasks::new_task_form>(
	  tasks::new_task_context{.db           = db,
	                          .users        = users,
	                          .capabilities = auth::capabilities_for(auth::role::student),
	                          .check        = fixed_actor(auth::capabilities_for(auth::role::student)),
	                          .viewer_id    = 9},
	  std::nullopt, tasks::new_task_mode::page, status, tasks::new_task_form::created_fn{});
	form->set_title_for_test("Sneaky");
	form->create_for_test(false);

	CHECK(db.list_tasks(false).empty());
	CHECK(render(host).find("You are no longer permitted to create tasks.") != std::string::npos);
}

TEST_CASE("filters: Mine, Unassigned and a type each narrow every column")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-filters"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     me      = users.create_user("me", "Mo Ender", auth::role::coach, auth::actor::system());
	const auto     other   = users.create_user("other", "Ota Her", auth::role::student, auth::actor::system());
	const auto     type_id = db.create_type("Outreach", "#336699");
	REQUIRE(me.has_value());
	REQUIRE(other.has_value());
	REQUIRE(type_id.has_value());

	auto mine_fields           = minimal_task("Mine to do");
	mine_fields.assignee_ids   = {me->user_id};
	const auto mine            = db.create_task(mine_fields, 1);
	auto       theirs_fields   = minimal_task("Theirs, typed");
	theirs_fields.assignee_ids = {other->user_id};
	theirs_fields.type_id      = *type_id;
	const auto theirs          = db.create_task(theirs_fields, 1);
	const auto nobody          = db.create_task(minimal_task("Nobody's"), 1);

	const auto board_for = [&](tasks::board_filter filter) {
		tasks::board_options options;
		options.filter = filter;
		return std::make_unique<tasks::board_view>(
		  db, users, coach_permissions(db), auth::capabilities_for(auth::role::coach),
		  fixed_actor(auth::capabilities_for(auth::role::coach)), me->user_id, options);
	};

	const auto all = board_for({});
	CHECK(find_card_for(all.get(), mine) != nullptr);
	CHECK(find_card_for(all.get(), theirs) != nullptr);
	CHECK(find_card_for(all.get(), nobody) != nullptr);

	const auto mine_board = board_for({tasks::board_filter::mine, std::nullopt});
	CHECK(find_card_for(mine_board.get(), mine) != nullptr);
	CHECK(find_card_for(mine_board.get(), theirs) == nullptr);
	CHECK(find_card_for(mine_board.get(), nobody) == nullptr);
	CHECK(headings(*mine_board)[0] == "To do (1)");

	const auto unassigned = board_for({tasks::board_filter::unassigned, std::nullopt});
	CHECK(find_card_for(unassigned.get(), nobody) != nullptr);
	CHECK(find_card_for(unassigned.get(), mine) == nullptr);

	const auto typed = board_for({tasks::board_filter::all, *type_id});
	CHECK(find_card_for(typed.get(), theirs) != nullptr);
	CHECK(find_card_for(typed.get(), mine) == nullptr);

	// The filter in force is marked as the current page; the others are
	// links to their own paths.
	auto* const current = anchor_to(*mine_board, "/tasks/mine");
	REQUIRE(current != nullptr);
	CHECK(current->attributeValue("aria-current") == "page");
	auto* const to_all = anchor_to(*mine_board, "/tasks");
	REQUIRE(to_all != nullptr);
	CHECK(to_all->attributeValue("aria-current").empty());
}

TEST_CASE("a filter with no matches says so, with a link back to All")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-filter-empty"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	db.create_task(minimal_task("Nobody's"), 1);

	tasks::board_options options;
	options.filter = {tasks::board_filter::mine, std::nullopt};
	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1,
	                        options};

	CHECK(render(board).find("No tasks match these filters.") != std::string::npos);
	auto* const back = anchor_to(board, "/tasks");
	REQUIRE(back != nullptr);

	// An unfiltered empty board is not "no match": nothing is filtered.
	tasks::task_db    empty_db{file.path() + "-empty"};
	tasks::board_view plain{empty_db,
	                        users,
	                        coach_permissions(empty_db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	CHECK(render(plain).find("No tasks match these filters.") == std::string::npos);
	std::filesystem::remove(file.path() + "-empty");
}

TEST_CASE("a blocked card carries the is-blocked class and the count")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-blocked"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     blocked = db.create_task(minimal_task("Wire the intake"), 1);
	const auto     blocker = db.create_task(minimal_task("Print the bracket"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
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
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-two-blockers"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     blocked = db.create_task(minimal_task("Wire the intake"), 1);
	const auto     one     = db.create_task(minimal_task("Print the bracket"), 1);
	const auto     two     = db.create_task(minimal_task("Order the belts"), 1);
	REQUIRE(db.add_blocker(blocked, one, 1).has_value());
	REQUIRE(db.add_blocker(blocked, two, 1).has_value());

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	const auto card  = find_card_for(&board, blocked);
	const auto badge = find_descendant_with_class(card, "card-blocked");
	REQUIRE(badge != nullptr);
	CHECK(text_of(badge).find("2 blockers") != std::string::npos);
	CHECK(text_of(badge).find("Blocked by") == std::string::npos);
}

TEST_CASE("a card with no live blocker carries neither")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-no-live-blocker"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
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
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	const auto card = find_card_for(&board, blocked);
	REQUIRE(card != nullptr);
	CHECK(card->styleClass().toUTF8().find("is-blocked") == std::string::npos);
	CHECK(find_descendant_with_class(card, "card-blocked") == nullptr);
}

TEST_CASE("a card holding another up says so, in its own class")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-holding-up"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     blocked = db.create_task(minimal_task("Wire the intake"), 1);
	const auto     blocker = db.create_task(minimal_task("Print the bracket"), 1);
	REQUIRE(db.add_blocker(blocked, blocker, 1).has_value());

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	const auto card = find_card_for(&board, blocker);
	REQUIRE(card != nullptr);
	CHECK(card->styleClass().toUTF8().find("is-blocked") == std::string::npos);
	CHECK(find_descendant_with_class(card, "card-blocked") == nullptr);

	const auto badge = find_descendant_with_class(card, "card-holding-up");
	REQUIRE(badge != nullptr);
	CHECK(text_of(badge).find("Holding up 1 task") != std::string::npos);
}

TEST_CASE("a card with checklist items shows the count, named")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-checklist-count"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     with    = db.create_task(minimal_task("With a list"), 1);
	const auto     without = db.create_task(minimal_task("Without"), 1);
	const auto     list    = db.add_checklist(with, "Pit", 1);
	REQUIRE(list.has_value());
	const auto items = db.add_items(*list, {"One", "Two"});
	REQUIRE(items.has_value());
	REQUIRE(db.set_ticked(items->front(), true, 1).has_value());

	tasks::board_view board{db,
	                        users,
	                        tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	const auto        html = render(board);
	INFO(html);
	CHECK(html.find("class=\"card-checklist\"") != std::string::npos);
	CHECK(html.find("role=\"img\"") != std::string::npos);
	CHECK(html.find("aria-label=\"Checklist: 1 of 2 done\"") != std::string::npos);
	CHECK(html.find("\u2611 1/2") != std::string::npos);

	CHECK(find_descendant_with_class(find_card_for(&board, with), "card-checklist") != nullptr);
	CHECK(find_descendant_with_class(find_card_for(&board, without), "card-checklist") == nullptr);
}

TEST_CASE("the board's own links are page links, never this tab's session")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-page-links"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	auto mine         = minimal_task("Mine");
	mine.assignee_ids = {1};
	const auto card   = db.create_task(mine, 1);

	tasks::board_options options;
	options.filter = {tasks::board_filter::mine, std::nullopt};
	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1,
	                        options};

	for(const std::string& path: std::vector<std::string>{"/tasks", "/tasks/mine", "/tasks/unassigned", "/tasks/new",
	                                                      "/tasks/new/done", "/tasks/" + std::to_string(card)})
	{
		CAPTURE(path);
		auto* const link = anchor_to(board, path);
		REQUIRE(link != nullptr);
		CHECK(link->link().type() == Wt::LinkType::Url);
		CHECK(link->link().url() == app.bookmarkUrl(path));
	}
}

TEST_CASE("choosing a type does not redraw the board; Apply goes to the filter")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-type-apply"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     type_id = db.create_type("Outreach", "#336699");
	REQUIRE(type_id.has_value());

	tasks::board_options options;
	options.filter = {tasks::board_filter::unassigned, std::nullopt};
	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1,
	                        options};
	app.setInternalPath("/tasks/unassigned");

	auto* const select = dynamic_cast<Wt::WComboBox*>(widget_with_id(&board, "board-type-filter"));
	REQUIRE(select != nullptr);
	select->setCurrentIndex(1);
	select->changed().emit();
	CHECK(app.internalPath() == "/tasks/unassigned");

	auto* const apply = button_with_id(board, "board-type-apply");
	REQUIRE(apply != nullptr);
	apply->clicked().emit(Wt::WMouseEvent{});
	CHECK(app.internalPath() == "/tasks/unassigned/type/" + std::to_string(*type_id));
}

TEST_CASE("creating a task after the sign-in ended writes nothing and touches no widget")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"new-task-signed-out"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	Wt::WContainerWidget host;
	status_region        status;
	status.attach(&host, "new-task-summary");
	auto* const form = host.addNew<tasks::new_task_form>(
	  tasks::new_task_context{.db           = db,
	                          .users        = users,
	                          .capabilities = auth::capabilities_for(auth::role::coach),
	                          .check        = signed_out_actor(),
	                          .viewer_id    = 1},
	  std::nullopt, tasks::new_task_mode::page, status, tasks::new_task_form::created_fn{});
	form->set_title_for_test("Bag the bumpers");
	form->create_for_test(false);

	CHECK(db.list_tasks(false).empty());
	// Neither emptied nor told anything.
	CHECK(form->title_for_test() == "Bag the bumpers");
	CHECK(toasts.said().empty());
	CHECK(status.summary()->text().empty());
}

// ── The quick look: a card's title opens its task in the board's popup ──────

namespace
{
	ui::modal_dialog* board_dialog(Wt::WWidget& root)
	{
		std::vector<ui::modal_dialog*> dialogs;
		collect<ui::modal_dialog>(&root, dialogs);
		for(auto* const d: dialogs)
		{
			if(d->id() == "board-dialog")
			{
				return d;
			}
		}
		return nullptr;
	}

	std::size_t editors_in(Wt::WWidget& root)
	{
		std::vector<tasks::task_editor*> editors;
		collect<tasks::task_editor>(&root, editors);
		return editors.size();
	}
} // namespace

TEST_CASE("a viewer who may not create tasks can open a quick look")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-student"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	// Every member toggle off: nothing this viewer could save.
	tasks::settings_entry locked{false, false, false, false, false};
	REQUIRE(db.update_settings(locked, 1).has_value());

	const auto        held = auth::capabilities_for(auth::role::student);
	tasks::board_view board{db, users, tasks::permissions_for(held, db.settings()), held, fixed_actor(held), 9};
	REQUIRE_FALSE(tasks::permissions_for(held, db.settings()).create_tasks);

	board.open_quick_look_for_test(id);
	CHECK(board.dialog_open_for_test());
	REQUIRE(board.quick_look_for_test() != nullptr);
	CHECK_FALSE(board.quick_look_for_test()->has_save_control());
	CHECK(board.new_task_form_for_test() == nullptr);
}

TEST_CASE("the quick look's title is the task's")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-title"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(id);
	CHECK(board.dialog_title_for_test() == "Fix the intake");
	auto* const dialog = board_dialog(board);
	REQUIRE(dialog != nullptr);
	CHECK(dialog->hasStyleClass("modal-dialog-wide"));
}

TEST_CASE("a status change in the quick look then a board Move is not stale")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-status"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(id);
	REQUIRE(board.quick_look_for_test() != nullptr);
	board.quick_look_for_test()->set_status_for_test(tasks::status::in_progress);
	REQUIRE(db.find_task(id)->task_status == tasks::status::in_progress);
	board.close_dialog_for_test();
	CHECK_FALSE(board.dialog_open_for_test());

	board.move_for_test(id, tasks::status::done);
	CHECK(board_says(board) == "Fix the intake moved to Done.");
	CHECK(db.find_task(id)->task_status == tasks::status::done);
}

TEST_CASE("a save after someone else's edit shows What changed in the quick look")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-conflict"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(id);
	auto* const editor = board.quick_look_for_test();
	REQUIRE(editor != nullptr);

	const auto           loaded = db.find_task(id).value();
	tasks::update_fields edit;
	edit.title = "Fix the intake (theirs)";
	REQUIRE(db.update_task(id, edit, loaded.version, /*actor_id=*/2).has_value());

	editor->set_title_for_test("Fix the intake (mine)");
	editor->save_for_test();
	CHECK(editor->has_conflict_detail());
	CHECK(board.dialog_open_for_test());
}

TEST_CASE("archiving from the quick look closes it and the card leaves the board")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-archive"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(id);
	REQUIRE(board.quick_look_for_test() != nullptr);
	board.quick_look_for_test()->press_archive_for_test();

	CHECK(db.find_task(id)->is_archived);
	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board.quick_look_for_test() == nullptr);
	CHECK(find_card_for(&board, id) == nullptr);
	CHECK(board_says(board) == "Fix the intake was archived.");
	CHECK(editors_in(board) == 0);
}

TEST_CASE("a task archived before the click does not open")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-gone"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	REQUIRE(find_card_for(&board, id) != nullptr);
	REQUIRE(db.archive_task(id, db.find_task(id)->version, 2).has_value());

	board.open_quick_look_for_test(id);
	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board.quick_look_for_test() == nullptr);
	CHECK(board_says(board) == "Fix the intake is no longer on the board.");
	CHECK(find_card_for(&board, id) == nullptr);
}

TEST_CASE("a task gone before the click gives focus to + New task, else the live region")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-gone-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);
	REQUIRE(db.archive_task(id, db.find_task(id)->version, 2).has_value());

	// The card title pressed is gone with the rebuild; focus goes where an
	// archive's close sends it.
	SECTION("a viewer who may create tasks: + New task")
	{
		tasks::board_view board{db,
		                        users,
		                        coach_permissions(db),
		                        auth::capabilities_for(auth::role::coach),
		                        fixed_actor(auth::capabilities_for(auth::role::coach)),
		                        1};
		board.open_quick_look_for_test(id);
		CHECK(board.focus_target_id() == "board-new-task");
	}
	SECTION("a viewer who may not: the live region, holding the announcement")
	{
		tasks::settings_entry locked{false, false, false, false, false};
		REQUIRE(db.update_settings(locked, 1).has_value());
		const auto        held = auth::capabilities_for(auth::role::student);
		tasks::board_view board{db, users, tasks::permissions_for(held, db.settings()), held, fixed_actor(held), 9};
		board.open_quick_look_for_test(id);
		const auto target = board.focus_target_id();
		REQUIRE_FALSE(target.empty());
		auto* const focused = dynamic_cast<Wt::WText*>(widget_with_id(&board, target));
		REQUIRE(focused != nullptr);
		CHECK(focused->text().toUTF8() == "Fix the intake is no longer on the board.");
	}
}

TEST_CASE("the quick look's heading and archive announcement follow a save after a stale refusal")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-stale-title"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(id);
	auto* const editor = board.quick_look_for_test();
	REQUIRE(editor != nullptr);

	tasks::update_fields theirs;
	theirs.title = "Fix the roller intake";
	REQUIRE(db.update_task(id, theirs, db.find_task(id)->version, /*actor_id=*/2).has_value());

	editor->set_title_for_test("Fix the roller intake");
	editor->save_for_test(); // refused stale; adopts their title
	REQUIRE(editor->has_conflict_detail());
	editor->save_for_test(); // saved, keeping it
	REQUIRE_FALSE(editor->has_conflict_detail());
	CHECK(board.dialog_title_for_test() == "Fix the roller intake");

	editor->press_archive_for_test();
	CHECK(board_says(board) == "Fix the roller intake was archived.");
}

TEST_CASE("closing a quick look after the sign-in ended does not redraw the board")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-close-signed-out"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	auto              signed_in = std::make_shared<bool>(true);
	const auto        held      = auth::capabilities_for(auth::role::coach);
	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        held,
	                        [signed_in, held] {
		                        return *signed_in ? std::optional<auth::capability_set>{held}
		                                          : std::optional<auth::capability_set>{};
	                        },
	                        1};
	board.open_quick_look_for_test(id);
	REQUIRE(board.dialog_open_for_test());

	// Another tab changed the password; meanwhile a task was added.
	*signed_in      = false;
	const auto late = db.create_task(minimal_task("Wire the arm"), 1);

	board.close_dialog_for_test();
	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board.quick_look_for_test() == nullptr);
	CHECK(editors_in(board) == 0);
	// Not redrawn from the database for an account no longer signed in.
	CHECK(find_card_for(&board, late) == nullptr);
	CHECK(find_card_for(&board, id) != nullptr);
}

TEST_CASE("a quick look after the sign-in ended opens nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-signed-out"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{
	  db, users, coach_permissions(db), auth::capabilities_for(auth::role::coach), signed_out_actor(), 1};
	board.open_quick_look_for_test(id);
	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(board.quick_look_for_test() == nullptr);
	CHECK(board_says(board).empty());
}

TEST_CASE("New task after a quick look is not wide and titled New task")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-then-new"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(id);
	board.close_dialog_for_test();

	board.open_new_task_for_test(std::nullopt);
	REQUIRE(board.dialog_open_for_test());
	CHECK(board.dialog_title_for_test() == "New task");
	auto* const dialog = board_dialog(board);
	REQUIRE(dialog != nullptr);
	CHECK_FALSE(dialog->hasStyleClass("modal-dialog-wide"));
	CHECK(board.quick_look_for_test() == nullptr);
	CHECK(board.new_task_form_for_test() != nullptr);
	CHECK(editors_in(board) == 0);
}

TEST_CASE("a second quick look shows only the second task")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-second"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     first  = db.create_task(minimal_task("Fix the intake"), 1);
	const auto     second = db.create_task(minimal_task("Wire the arm"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(first);
	board.close_dialog_for_test();
	board.open_quick_look_for_test(second);

	REQUIRE(board.quick_look_for_test() != nullptr);
	CHECK(board.dialog_title_for_test() == "Wire the arm");
	CHECK(board.quick_look_for_test()->title_value() == "Wire the arm");
	CHECK(editors_in(board) == 1);
}

TEST_CASE("a card's title opens the quick look on a plain click only")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-click"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 1);

	tasks::board_view         board{db,
                          users,
                          coach_permissions(db),
                          auth::capabilities_for(auth::role::coach),
                          fixed_actor(auth::capabilities_for(auth::role::coach)),
                          1};
	Wt::WAnchor*              title = nullptr;
	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(&board, anchors);
	for(auto* const a: anchors)
	{
		if(a->hasStyleClass("card-title"))
		{
			title = a;
		}
	}
	REQUIRE(title != nullptr);
	// Still a page link for a new tab and for no JavaScript.
	CHECK(title->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(id)));
	CHECK(title->attributeValue("data-in-place") == "");
	CHECK(render(board).find("data-in-place") != std::string::npos);

	// A Ctrl-click: Wt reports it, and the handler must leave it to the href.
	Wt::JavaScriptEvent ctrl{};
	ctrl.modifiers = Wt::KeyboardModifier::Control;
	title->clicked().emit(Wt::WMouseEvent{ctrl});
	CHECK_FALSE(board.dialog_open_for_test());

	title->clicked().emit(Wt::WMouseEvent{});
	CHECK(board.dialog_open_for_test());
	CHECK(board.dialog_title_for_test() == "Fix the intake");
}

namespace
{
	// Viewer 1's unread rows on one task.
	std::size_t unread_on(tasks::task_db& db, long long task_id)
	{
		const auto rows = db.notifications_for(1, false, 0, 0);
		return static_cast<std::size_t>(
		  std::ranges::count_if(rows, [task_id](const auto& row) { return row.task_id == task_id; }));
	}
} // namespace

TEST_CASE("opening the quick look marks that task read and calls on_viewed")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-viewed"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     a = db.create_task(minimal_task("Fix the intake"), 7);
	const auto     b = db.create_task(minimal_task("Order bearings"), 7);
	db.set_watching(1, a, true);
	db.set_watching(1, b, true);
	REQUIRE(db.post_comment(a, 7, "starting on this", {}) != 0);
	REQUIRE(db.post_comment(a, 7, "half done", {}) != 0);
	REQUIRE(db.post_comment(b, 7, "ordered", {}) != 0);
	REQUIRE(unread_on(db, a) == 2);

	int                  viewed = 0;
	tasks::board_options options;
	options.on_viewed = [&viewed] { ++viewed; };
	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1,
	                        options};

	board.open_quick_look_for_test(a);
	REQUIRE(board.dialog_open_for_test());
	CHECK(unread_on(db, a) == 0);
	CHECK(unread_on(db, b) == 1);
	CHECK(viewed == 1);

	// Nothing left unread: still called, so a count that drifted is put right.
	board.close_dialog_for_test();
	board.open_quick_look_for_test(a);
	CHECK(viewed == 2);
	CHECK(db.unread_count(1) == 1);
}

TEST_CASE("the quick look on an archived or vanished task marks nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-viewed-gone"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Fix the intake"), 7);
	db.set_watching(1, id, true);
	REQUIRE(db.post_comment(id, 7, "starting on this", {}) != 0);

	int                  viewed = 0;
	tasks::board_options options;
	options.on_viewed = [&viewed] { ++viewed; };
	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1,
	                        options};
	REQUIRE(db.archive_task(id, db.find_task(id)->version, 2).has_value());
	const auto before = db.unread_count(1);
	REQUIRE(before >= 1);

	board.open_quick_look_for_test(id);
	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(db.unread_count(1) == before);

	board.open_quick_look_for_test(999999);
	CHECK_FALSE(board.dialog_open_for_test());
	CHECK(db.unread_count(1) == before);
	CHECK(viewed == 0);
}

// ── Dragging a card between columns ─────────────────────────────────────────

namespace
{
	std::vector<long long> ids_in(tasks::task_db& db, tasks::status column)
	{
		std::vector<long long> out;
		for(const auto& t: db.list_tasks(false))
		{
			if(t.task_status == column)
			{
				out.push_back(t.id);
			}
		}
		return out;
	}
}

TEST_CASE("a drop moves the card to the top of its new column and announces it")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     a  = db.create_task(minimal_task("First"), 1);
	const auto     b  = db.create_task(minimal_task("Second"), 1);
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);
	REQUIRE(db.move_task(a, tasks::status::in_progress, 0, db.find_task(a)->version, 1));
	REQUIRE(db.move_task(b, tasks::status::in_progress, 0, db.find_task(b)->version, 1));

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.drop_for_test(std::to_string(id), "in_progress");

	CHECK(board_says(board) == "Chassis mount moved to In progress.");
	CHECK(db.find_task(id)->task_status == tasks::status::in_progress);
	const auto column = ids_in(db, tasks::status::in_progress);
	REQUIRE(column.size() == 3);
	CHECK(column.front() == id);
}

TEST_CASE("a drop with an unknown status, a non-numeric id or onto its own column does nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-noop"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id      = db.create_task(minimal_task("Chassis mount"), 1);
	const auto     version = db.find_task(id)->version;

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.drop_for_test(std::to_string(id), "sideways");
	CHECK(board_says(board).empty());
	board.drop_for_test("abc", "done");
	CHECK(board_says(board).empty());
	board.drop_for_test(std::to_string(id) + "x", "done");
	CHECK(board_says(board).empty());
	board.drop_for_test(std::to_string(id), "todo");
	CHECK(board_says(board).empty());
	CHECK(db.find_task(id)->version == version);
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
}

TEST_CASE("a stale drop gives the menu's sentence")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-stale"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	REQUIRE(db.move_task(id, tasks::status::review, 0, db.find_task(id)->version, 1));

	board.drop_for_test(std::to_string(id), "done");

	CHECK(board_says(board) ==
	      "Chassis mount was not moved: someone else moved it to Review. The board has been updated.");
}

TEST_CASE("a drop by a viewer no longer permitted is refused")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-refused"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Wire the drivetrain"), 1);

	tasks::board_view board{db,
	                        users,
	                        student_permissions(db),
	                        auth::capabilities_for(auth::role::student),
	                        fixed_actor(auth::capabilities_for(auth::role::student)),
	                        9};

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	board.drop_for_test(std::to_string(id), "in_progress");

	CHECK(board_says(board) == "You are no longer permitted to move cards.");
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
	// The refusal's rebuild takes dragging away from the board.
	CHECK(render(board).find("data-drag=\"off\"") != std::string::npos);
	CHECK(render(board).find("data-drag=\"on\"") == std::string::npos);
}

TEST_CASE("after a drop, focus goes to the moved card's move button without setFocus")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	board.drop_for_test(std::to_string(id), "in_progress");

	CHECK_FALSE(board.move_button_id_for(id).empty());
	CHECK(board.focus_target_id() == board.move_button_id_for(id));
	// WApplication::focus() is the id setFocus last set; a drag must leave it
	// alone (setFocus scrolls, ui::focus_in_place does not).
	CHECK(app.focus().empty());

	// The menu still uses setFocus.
	board.move_for_test(id, tasks::status::review);
	CHECK(app.focus() == board.move_button_id_for(id));
}

TEST_CASE("cards and columns carry the drag data, and the board says whether dragging is allowed")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drag-markup"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	const auto html = render(board);
	CHECK(html.find("data-drag=\"on\"") != std::string::npos);
	CHECK(html.find("data-task-id=\"" + std::to_string(id) + "\"") != std::string::npos);
	CHECK(html.find("data-status=\"todo\"") != std::string::npos);
	for(const auto column: tasks::all_statuses)
	{
		CHECK(html.find("data-status=\"" + std::string{tasks::to_string(column)} + "\"") != std::string::npos);
		CHECK(html.find("data-drop-label=\"" + std::string{tasks::status_label(column)} + "\"") != std::string::npos);
	}

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);
	tasks::board_view student{db,
	                          users,
	                          student_permissions(db),
	                          auth::capabilities_for(auth::role::student),
	                          fixed_actor(auth::capabilities_for(auth::role::student)),
	                          9};
	const auto        restricted = render(student);
	CHECK(restricted.find("data-drag=\"off\"") != std::string::npos);
	CHECK(restricted.find("data-drag=\"on\"") == std::string::npos);
}

// A refused drop rebuilds the board, removing the element the press had
// focused; without a focus of its own in that same update, Wt.js focuses the
// last element it saw focused (a tab or chip at the top) and the page jumps.
TEST_CASE("a refused drop focuses in place: the card's move button when it is still there")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-stale-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	REQUIRE(db.move_task(id, tasks::status::review, 0, db.find_task(id)->version, 1));
	board.drop_for_test(std::to_string(id), "done");

	REQUIRE(board_says(board).starts_with("Chassis mount was not moved"));
	CHECK_FALSE(board.move_button_id_for(id).empty());
	CHECK(board.focus_target_id() == board.move_button_id_for(id));
	CHECK(app.focus().empty());
}

TEST_CASE("a drop on a task that is archived or was not on the board focuses in place")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-gone-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};

	SECTION("archived since the board was drawn")
	{
		REQUIRE(db.archive_task(id, db.find_task(id)->version, 1).has_value());
		board.drop_for_test(std::to_string(id), "done");
		// Archiving bumps the version: refused as stale, and the card is no
		// longer on the board to take focus.
		CHECK(board_says(board) ==
		      "Chassis mount was not moved: someone else changed it while you were looking. The board has been "
		      "updated.");
		CHECK(board.move_button_id_for(id).empty());
		CHECK_FALSE(board.focus_elsewhere_id_for_test().empty());
		CHECK(board.focus_target_id() == board.focus_elsewhere_id_for_test());
		CHECK(app.focus().empty());
	}
	SECTION("never on this board: the rebuild shows it, and its move button takes focus")
	{
		const auto later = db.create_task(minimal_task("Later"), 1);
		board.drop_for_test(std::to_string(later), "done");
		CHECK(board_says(board) == "That task no longer exists. The board has been updated.");
		CHECK_FALSE(board.move_button_id_for(later).empty());
		CHECK(board.focus_target_id() == board.move_button_id_for(later));
		CHECK(app.focus().empty());
	}
}

TEST_CASE("a drop by a viewer no longer permitted focuses the board's fallback in place")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-refused-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Wire the drivetrain"), 1);

	tasks::board_view board{db,
	                        users,
	                        student_permissions(db),
	                        auth::capabilities_for(auth::role::student),
	                        fixed_actor(auth::capabilities_for(auth::role::student)),
	                        9};

	auto settings                      = db.settings();
	settings.allow_member_move_columns = false;
	REQUIRE(db.update_settings(settings, 1) == 1);

	board.drop_for_test(std::to_string(id), "in_progress");

	REQUIRE(board_says(board) == "You are no longer permitted to move cards.");
	CHECK_FALSE(board.focus_elsewhere_id_for_test().empty());
	CHECK(board.focus_target_id() == board.focus_elsewhere_id_for_test());
	CHECK(app.focus().empty());
}

TEST_CASE("a drop after the sign-in ended focuses nothing")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-drop-signed-out-focus"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id = db.create_task(minimal_task("Chassis mount"), 1);

	tasks::board_view board{
	  db, users, coach_permissions(db), auth::capabilities_for(auth::role::coach), signed_out_actor(), 1};

	board.drop_for_test(std::to_string(id), "done");

	CHECK(board_says(board).empty());
	CHECK(board.focus_target_id().empty());
	CHECK(app.focus().empty());
	CHECK(db.find_task(id)->task_status == tasks::status::todo);
}

TEST_CASE("inside the quick look, Revert changes… and a comment's Delete ask over it, in the board's popup",
          "[confirm]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	temp_db        file{"board-quick-look-confirm"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     id      = db.create_task(minimal_task("Fix the intake"), 1);
	const auto     comment = db.post_comment(id, 1, "A note", {});
	REQUIRE(comment != 0);

	tasks::board_view board{db,
	                        users,
	                        coach_permissions(db),
	                        auth::capabilities_for(auth::role::coach),
	                        fixed_actor(auth::capabilities_for(auth::role::coach)),
	                        1};
	board.open_quick_look_for_test(id);
	auto* const editor = board.quick_look_for_test();
	REQUIRE(editor != nullptr);
	auto* const confirm = dynamic_cast<ui::modal_dialog*>(board.findById("board-confirm"));
	REQUIRE(confirm != nullptr);
	CHECK_FALSE(confirm->is_open());

	// The revert asks in the board's popup, over the quick look.
	editor->set_title_for_test("Typed");
	dynamic_cast<Wt::WPushButton*>(editor->findById("task-revert"))->clicked().emit(Wt::WMouseEvent{});
	CHECK(confirm->is_open());
	CHECK(board.dialog_open_for_test());
	CHECK(confirm->title() == "Revert your changes to Title?");
	dynamic_cast<Wt::WPushButton*>(board.findById("task-revert-action"))->clicked().emit(Wt::WMouseEvent{});
	CHECK_FALSE(confirm->is_open());
	CHECK(board.dialog_open_for_test());
	CHECK(editor->title_value() == "Fix the intake");

	// A comment's Delete, the same.
	const auto suffix = std::to_string(comment);
	dynamic_cast<Wt::WPushButton*>(editor->findById("comment-delete-" + suffix))->clicked().emit(Wt::WMouseEvent{});
	CHECK(confirm->is_open());
	CHECK(confirm->title() == "Delete this comment?");
	CHECK(board.dialog_open_for_test());
	CHECK_FALSE(db.comments_for(id).front().is_deleted);
	dynamic_cast<Wt::WPushButton*>(board.findById("comment-delete-confirm-" + suffix + "-action"))
	  ->clicked()
	  .emit(Wt::WMouseEvent{});
	CHECK(db.comments_for(id).front().is_deleted);
	CHECK_FALSE(confirm->is_open());
	CHECK(board.dialog_open_for_test());
}

// ── The board in place (spec 2026-12-15-dynamic-updates-design.md) ──────
//
// A tick's live_update() draws another writer's change where it happened:
// only the cards that differ are redrawn, each tinted for a moment, and a
// focused card's control follows it. Another writer here is the same file
// written through task_db while the board is open, as another tab would.

namespace
{
	struct live_board
	{
		Wt::Test::WTestEnvironment         env;
		Wt::WApplication                   app{env};
		test_support::toast_capture        toasts;
		temp_db                            file;
		tasks::task_db                     db{file.path()};
		auth::user_db                      users{file.path()};
		std::unique_ptr<tasks::board_view> board;

		explicit live_board(const std::string& stem): file{stem} {}

		void open(tasks::board_options options = {}, long long viewer = 1)
		{
			board = std::make_unique<tasks::board_view>(
			  db, users, tasks::permissions_for(auth::capabilities_for(auth::role::coach), db.settings()),
			  auth::capabilities_for(auth::role::coach), fixed_actor(auth::capabilities_for(auth::role::coach)), viewer,
			  std::move(options));
		}

		// A tick, with the focus and the popups holding work as the browser
		// would report them.
		void tick(std::string focused = {}, std::vector<std::string> dirty = {})
		{
			board->set_live_facts({.focused_id = std::move(focused), .dirty_dialogs = std::move(dirty)});
			board->live_update();
		}

		Wt::WContainerWidget* card(long long id) { return find_card_for(board.get(), id); }

		std::string column_of(long long id)
		{
			auto* const c = card(id);
			return c == nullptr ? std::string{} : c->attributeValue("data-status").toUTF8();
		}

		void move(long long id, tasks::status to)
		{
			REQUIRE(db.move_task(id, to, 0, db.find_task(id).value().version, 2).has_value());
		}
	};
} // namespace

TEST_CASE("live: another writer's move is drawn in place, tinted and counted, and nothing else is redrawn")
{
	live_board b{"board-live-move"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	const auto wire  = b.db.create_task(minimal_task("Wire"), 1);
	b.open();
	auto* const wire_card = b.card(wire);
	REQUIRE(wire_card != nullptr);

	b.move(mount, tasks::status::review);
	b.tick();

	CHECK(b.column_of(mount) == "review");
	CHECK(b.card(mount)->hasStyleClass("board-card-updated"));
	// The card that only closed up is the same widget, untinted.
	CHECK(b.card(wire) == wire_card);
	CHECK_FALSE(wire_card->hasStyleClass("board-card-updated"));
	const auto h2s = headings(*b.board);
	CHECK(h2s[0] == "To do (1)");
	CHECK(h2s[2] == "Review (1)");
	// Silent: the focus was not on the card.
	CHECK(board_says(*b.board).empty());
	CHECK(b.board->focus_target_id().empty());

	// The next tick with nothing new draws nothing, and the tint is let go.
	auto* const moved = b.card(mount);
	b.tick();
	CHECK(b.card(mount) == moved);
}

TEST_CASE("live: the focused card's control follows it to its new column, and the move is said")
{
	live_board b{"board-live-focus"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.db.create_task(minimal_task("Wire"), 1);
	b.open();
	const auto old_button = b.board->move_button_id_for(mount);
	REQUIRE_FALSE(old_button.empty());

	b.move(mount, tasks::status::review);
	b.tick(old_button);

	const auto new_button = b.board->move_button_id_for(mount);
	CHECK_FALSE(new_button.empty());
	CHECK(b.board->focus_target_id() == new_button);
	CHECK(board_says(*b.board) == "Mount moved to Review.");
	// In place: never setFocus, which scrolls.
	CHECK(b.app.focus().empty());
}

TEST_CASE("live: a focused title follows a card changed in place, with nothing said")
{
	live_board b{"board-live-title"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.open();
	const auto old_title = b.board->card_title_id_for(mount);

	auto       fields = tasks::update_fields{.title = "Mount the chassis"};
	const auto t      = b.db.find_task(mount).value();
	REQUIRE(b.db.update_task(mount, fields, t.version, 2).has_value());
	b.tick(old_title);

	CHECK(b.board->card_title_id_for(mount) != old_title);
	CHECK(b.board->focus_target_id() == b.board->card_title_id_for(mount));
	CHECK(b.column_of(mount) == "todo");
	CHECK(b.card(mount)->hasStyleClass("board-card-updated"));
	CHECK(text_of(b.card(mount)).find("Mount the chassis") != std::string::npos);
	CHECK(board_says(*b.board).empty());
}

TEST_CASE("live: an archived focused card sends the focus to its column's heading")
{
	live_board b{"board-live-archive"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.db.create_task(minimal_task("Wire"), 1);
	b.open();
	const auto title   = b.board->card_title_id_for(mount);
	const auto heading = b.board->column_heading_id_for(tasks::status::todo);
	REQUIRE_FALSE(heading.empty());

	REQUIRE(b.db.archive_task(mount, b.db.find_task(mount).value().version, 2).has_value());
	b.tick(title);

	CHECK(b.card(mount) == nullptr);
	CHECK(b.board->focus_target_id() == heading);
	CHECK(board_says(*b.board) == "Mount was archived.");
	CHECK(headings(*b.board)[0] == "To do (1)");
}

TEST_CASE("live: on Mine, a card whose viewer is unassigned elsewhere leaves like an archive, unsaid")
{
	live_board b{"board-live-mine"};
	const auto me = b.users.create_user("me", "Mo Ender", auth::role::coach, auth::actor::system());
	REQUIRE(me.has_value());
	auto f                     = minimal_task("Mount");
	f.assignee_ids             = {me->user_id};
	const auto           mount = b.db.create_task(f, 1);
	tasks::board_options options;
	options.filter = {tasks::board_filter::mine, std::nullopt};
	b.open(options, me->user_id);
	const auto title   = b.board->card_title_id_for(mount);
	const auto heading = b.board->column_heading_id_for(tasks::status::todo);

	const auto t = b.db.find_task(mount).value();
	REQUIRE(b.db.update_task(mount, tasks::update_fields{.title = t.title}, t.version, 2).has_value());
	b.tick(title);

	CHECK(b.card(mount) == nullptr);
	CHECK(b.board->focus_target_id() == heading);
	// Not archived: it only no longer matches this board.
	CHECK(board_says(*b.board).find("archived") == std::string::npos);
	CHECK(text_of(b.board.get()).find("No tasks match these filters.") != std::string::npos);
}

TEST_CASE("live: a new card is added at its place, tinted")
{
	live_board b{"board-live-add"};
	b.db.create_task(minimal_task("Mount"), 1);
	b.open();

	const auto wire = b.db.create_task(minimal_task("Wire"), 2);
	b.tick();

	REQUIRE(b.card(wire) != nullptr);
	CHECK(b.column_of(wire) == "todo");
	CHECK(b.card(wire)->hasStyleClass("board-card-updated"));
	CHECK(headings(*b.board)[0] == "To do (2)");
}

TEST_CASE("live: with a move menu open nothing changes until it closes")
{
	live_board b{"board-live-menu"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	const auto wire  = b.db.create_task(minimal_task("Wire"), 1);
	b.open();
	auto* const menu_button = button_with_id(*b.board, b.board->move_button_id_for(wire));
	REQUIRE(menu_button != nullptr);
	menu_button->clicked().emit(Wt::WMouseEvent{});
	REQUIRE(b.board->move_menu_open_for_test(wire));
	auto* const before = b.card(mount);

	b.move(mount, tasks::status::done);
	b.tick();
	CHECK(b.card(mount) == before);
	CHECK(b.column_of(mount) == "todo");
	CHECK(b.board->move_menu_open_for_test(wire));

	b.board->move_outside_press_for_test().emit();
	b.tick();
	CHECK(b.column_of(mount) == "done");
}

TEST_CASE("live: the New task popup holding typing holds the board; a clean one does not")
{
	live_board b{"board-live-new-task"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.open();
	b.board->open_new_task_for_test(std::nullopt);
	REQUIRE(b.board->dialog_open_for_test());

	b.move(mount, tasks::status::done);
	b.tick({}, {"board-dialog"});
	CHECK(b.column_of(mount) == "todo");
	CHECK(b.board->dialog_open_for_test());

	b.tick();
	CHECK(b.column_of(mount) == "done");
	CHECK(b.board->dialog_open_for_test());
}

TEST_CASE("live: a moved focused card is said as a toast, and a refusal on show stays in the summary")
{
	live_board b{"board-live-refusal-stays"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	const auto wire  = b.db.create_task(minimal_task("Wire"), 1);
	b.open();

	// A stale move refused: said in the summary, which stays until the board
	// next speaks of a press.
	b.move(mount, tasks::status::done);
	b.board->move_for_test(mount, tasks::status::review);
	const std::string refusal = "Mount was not moved: someone else moved it to Done. The board has been updated.";
	REQUIRE(board_says(*b.board) == refusal);

	b.move(wire, tasks::status::review);
	b.tick(b.board->move_button_id_for(wire));

	CHECK(b.column_of(wire) == "review");
	auto* const summary = dynamic_cast<Wt::WText*>(b.board->findById("board-summary"));
	REQUIRE(summary != nullptr);
	CHECK_FALSE(summary->isHidden());
	CHECK(summary->text().toUTF8() == refusal);
	auto* const area = dynamic_cast<ui::toast_area*>(b.app.findWidget("toasts"));
	REQUIRE(area != nullptr);
	CHECK(area->said() == "Wire moved to Review.");
}

TEST_CASE("live: a quick look opened after New task lets go of the New task form, even on a task gone since")
{
	live_board b{"board-live-quick-look-form"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.open();
	b.board->open_new_task_for_test(std::nullopt);
	REQUIRE(b.board->new_task_form_for_test() != nullptr);
	b.board->close_dialog_for_test();

	REQUIRE(b.db.archive_task(mount, b.db.find_task(mount).value().version, 2).has_value());
	b.board->open_quick_look_for_test(mount);

	CHECK(b.board->new_task_form_for_test() == nullptr);
}

TEST_CASE("live: a change no card draws redraws nothing")
{
	live_board b{"board-live-quiet"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.open();
	auto* const before = b.card(mount);

	auto t = b.db.find_task(mount).value();
	REQUIRE(
	  b.db
	    .update_task(mount, tasks::update_fields{.title = t.title, .description = "Use 4-40 screws."}, t.version, 2)
	    .has_value());
	b.db.post_comment(mount, 2, "Done?", {});
	b.tick();

	CHECK(b.card(mount) == before);
	CHECK_FALSE(before->hasStyleClass("board-card-updated"));
}

TEST_CASE("live: this tab's own move draws nothing again at the next tick")
{
	live_board b{"board-live-own"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.open();
	b.board->move_for_test(mount, tasks::status::review);
	auto* const moved = b.card(mount);

	b.tick();
	CHECK(b.card(mount) == moved);
	CHECK_FALSE(moved->hasStyleClass("board-card-updated"));
}

TEST_CASE("live: a card still tinted can change again or leave at the next tick")
{
	live_board b{"board-live-retint"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	const auto wire  = b.db.create_task(minimal_task("Wire"), 1);
	b.open();

	b.move(mount, tasks::status::review);
	b.move(wire, tasks::status::review);
	b.tick();
	REQUIRE(b.card(mount)->hasStyleClass("board-card-updated"));

	// Within its two seconds: moved again, and the other archived.
	b.move(mount, tasks::status::done);
	REQUIRE(b.db.archive_task(wire, b.db.find_task(wire).value().version, 2).has_value());
	b.tick();
	CHECK(b.column_of(mount) == "done");
	CHECK(b.card(mount)->hasStyleClass("board-card-updated"));
	CHECK(b.card(wire) == nullptr);
}

TEST_CASE("live: an open quick look gets its note from the board's tick, even for a change no card draws")
{
	live_board b{"board-live-quick-look-note"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	b.open();
	b.board->open_quick_look_for_test(mount);
	auto* const editor = b.board->quick_look_for_test();
	REQUIRE(editor != nullptr);
	editor->set_title_for_test("Mount, typed");

	auto t = b.db.find_task(mount).value();
	REQUIRE(
	  b.db
	    .update_task(mount, tasks::update_fields{.title = t.title, .description = "Use 4-40 screws."}, t.version, 2)
	    .has_value());
	b.tick({}, {"board-dialog"});

	auto* const note = dynamic_cast<Wt::WText*>(b.board->findById("quick-look-changed"));
	REQUIRE(note != nullptr);
	CHECK(note->text().toUTF8() == "This task was changed since you opened it. Reload it to see the change.");
	CHECK(b.board->quick_look_for_test() == editor);
	CHECK(editor->title_value() == "Mount, typed");
}

TEST_CASE("live: a tick elsewhere sets the card's count in place, untinted")
{
	live_board b{"board-live-checklist"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	const auto wire  = b.db.create_task(minimal_task("Wire"), 1);
	const auto list  = b.db.add_checklist(mount, "Pit", 1);
	REQUIRE(list.has_value());
	const auto items = b.db.add_items(*list, {"One", "Two"});
	REQUIRE(items.has_value());
	REQUIRE(b.db.set_ticked(items->front(), true, 1).has_value());
	b.open();
	auto* const wire_card  = b.card(wire);
	auto* const mount_card = b.card(mount);
	REQUIRE(wire_card != nullptr);
	// Ids as well as pointers: a card drawn again may reuse the old one's memory.
	const auto  wire_id  = wire_card->id();
	const auto  mount_id = mount_card->id();
	auto* const before   = find_descendant_with_class(mount_card, "card-checklist");
	REQUIRE(before != nullptr);
	CHECK(text_of(before).find("1/2") != std::string::npos);

	REQUIRE(b.db.set_ticked(items->back(), true, 2).has_value());
	b.tick();

	REQUIRE(b.card(mount)->id() == mount_id);
	auto* const after = find_descendant_with_class(mount_card, "card-checklist");
	REQUIRE(after != nullptr);
	CHECK(text_of(after).find("2/2") != std::string::npos);
	CHECK(after->attributeValue("aria-label") == "Checklist: 2 of 2 done");
	CHECK_FALSE(mount_card->hasStyleClass("board-card-updated"));
	REQUIRE(b.card(wire)->id() == wire_id);
	CHECK_FALSE(wire_card->hasStyleClass("board-card-updated"));
	CHECK(board_says(*b.board).empty());

	// A first checklist on a card with none: the count is added in place.
	const auto wire_list = b.db.add_checklist(wire, "Bench", 1);
	REQUIRE(wire_list.has_value());
	REQUIRE(b.db.add_items(*wire_list, {"Solder"}).has_value());
	b.tick();
	REQUIRE(b.card(wire)->id() == wire_id);
	auto* const added = find_descendant_with_class(wire_card, "card-checklist");
	REQUIRE(added != nullptr);
	CHECK(text_of(added).find("0/1") != std::string::npos);
	CHECK_FALSE(wire_card->hasStyleClass("board-card-updated"));
}

TEST_CASE("live: a title changed and a box ticked at once redraws the card, tinted, with the new count")
{
	live_board b{"board-live-checklist-title"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	const auto list  = b.db.add_checklist(mount, "Pit", 1);
	REQUIRE(list.has_value());
	const auto items = b.db.add_items(*list, {"One", "Two"});
	REQUIRE(items.has_value());
	b.open();
	// The id, not the pointer: a card drawn again may reuse the old one's memory.
	const auto mount_card = b.card(mount)->id();

	const auto t = b.db.find_task(mount).value();
	REQUIRE(b.db.update_task(mount, tasks::update_fields{.title = "Mount the arm"}, t.version, 2).has_value());
	REQUIRE(b.db.set_ticked(items->front(), true, 2).has_value());
	b.tick();

	CHECK(b.card(mount)->id() != mount_card);
	CHECK(b.card(mount)->hasStyleClass("board-card-updated"));
	CHECK(text_of(b.card(mount)).find("Mount the arm") != std::string::npos);
	auto* const count = find_descendant_with_class(b.card(mount), "card-checklist");
	REQUIRE(count != nullptr);
	CHECK(text_of(count).find("1/2") != std::string::npos);
}

TEST_CASE("live: a card's last checklist deleted elsewhere takes its count away, untinted")
{
	live_board b{"board-live-checklist-gone"};
	const auto mount = b.db.create_task(minimal_task("Mount"), 1);
	const auto list  = b.db.add_checklist(mount, "Pit", 1);
	REQUIRE(list.has_value());
	REQUIRE(b.db.add_items(*list, {"One"}).has_value());
	REQUIRE(b.db.set_ticked(b.db.checklists_for(mount).front().items.front().id, true, 1).has_value());
	b.open();
	auto* const mount_card = b.card(mount);
	const auto  mount_id   = mount_card->id();
	REQUIRE(find_descendant_with_class(mount_card, "card-checklist") != nullptr);

	REQUIRE(b.db.delete_checklist(*list, "Pit", 1, 2).has_value());
	b.tick();

	REQUIRE(b.card(mount)->id() == mount_id);
	CHECK(find_descendant_with_class(mount_card, "card-checklist") == nullptr);
	CHECK_FALSE(mount_card->hasStyleClass("board-card-updated"));
}

// ── Searching the board (spec 2026-12-17-checklists-copy-search-design.md,
// Part 3) ──────────────────────────────────────────────────────────────

namespace
{
	// The column's section (data-status), or null.
	Wt::WContainerWidget* column_section(Wt::WWidget* root, tasks::status column)
	{
		std::vector<Wt::WContainerWidget*> boxes;
		collect<Wt::WContainerWidget>(root, boxes);
		for(auto* const box: boxes)
		{
			if(box->hasStyleClass("board-column") &&
			   box->attributeValue("data-status") == std::string{tasks::to_string(column)})
			{
				return box;
			}
		}
		return nullptr;
	}

	// The column's "No matching tasks." as shown, or empty when none shows.
	std::string column_empty_text(Wt::WWidget* root, tasks::status column)
	{
		auto* const section = column_section(root, column);
		if(section == nullptr)
		{
			return {};
		}
		std::vector<Wt::WText*> texts;
		collect<Wt::WText>(section, texts);
		for(auto* const t: texts)
		{
			if(t->hasStyleClass("board-column-empty") && !t->isHidden())
			{
				return t->text().toUTF8();
			}
		}
		return {};
	}

	// The search fixture: "Order omni wheels" (To do), "Pack spares" with a
	// checklist item "AA batteries" (In progress), "Paint the pit" (Done),
	// and an archived "Old wheels".
	struct search_tasks
	{
		long long wheels{0};
		long long spares{0};
		long long pit{0};
		long long old_wheels{0};

		explicit search_tasks(tasks::task_db& db)
		{
			wheels             = db.create_task(minimal_task("Order omni wheels"), 1);
			auto spares_task   = minimal_task("Pack spares");
			spares_task.status = tasks::status::in_progress;
			spares             = db.create_task(spares_task, 1);
			const auto list    = db.add_checklist(spares, "Bag", 1);
			REQUIRE(list.has_value());
			REQUIRE(db.add_items(*list, {"AA batteries"}).has_value());
			auto pit_task   = minimal_task("Paint the pit");
			pit_task.status = tasks::status::done;
			pit             = db.create_task(pit_task, 1);
			old_wheels      = db.create_task(minimal_task("Old wheels"), 1);
			REQUIRE(db.archive_task(old_wheels, db.find_task(old_wheels)->version, 1).has_value());
		}
	};

	std::unique_ptr<tasks::board_view> search_board(tasks::task_db& db, auth::user_db& users,
	                                                tasks::board_filter filter = {})
	{
		tasks::board_options options;
		options.filter = std::move(filter);
		return std::make_unique<tasks::board_view>(
		  db, users, coach_permissions(db), auth::capabilities_for(auth::role::coach),
		  fixed_actor(auth::capabilities_for(auth::role::coach)), 1, std::move(options));
	}
} // namespace

TEST_CASE("a search in the address shows only matching cards, in their own order", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-address"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};

	const auto board = search_board(db, users, {tasks::board_filter::all, std::nullopt, "wheels"});
	CHECK(find_card_for(board.get(), t.wheels) != nullptr);
	CHECK(find_card_for(board.get(), t.spares) == nullptr);
	CHECK(find_card_for(board.get(), t.pit) == nullptr);
	CHECK(column_empty_text(board.get(), tasks::status::todo).empty());
	CHECK(column_empty_text(board.get(), tasks::status::in_progress) == "No matching tasks.");
	CHECK(column_empty_text(board.get(), tasks::status::done) == "No matching tasks.");
	CHECK(board->search_status_for_test() == "1 task found.");
	CHECK(headings(*board)[0] == "To do (1)");

	// The box holds the query from the address.
	auto* const box = dynamic_cast<Wt::WLineEdit*>(widget_with_id(board.get(), "board-search"));
	REQUIRE(box != nullptr);
	CHECK(box->text().toUTF8() == "wheels");
	CHECK(box->attributeValue("type") == "search");
	CHECK(box->attributeValue("autocomplete") == "off");
	CHECK(box->placeholderText().toUTF8() == "Search tasks…");

	// Without a query no column says "No matching tasks." and nothing is counted.
	const auto plain = search_board(db, users);
	CHECK(column_empty_text(plain.get(), tasks::status::review).empty());
	CHECK(plain->search_status_for_test().empty());
}

TEST_CASE("the board's search never shows an archived task", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-archived"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};

	const auto board = search_board(db, users, {tasks::board_filter::all, std::nullopt, "old wheels"});
	CHECK(find_card_for(board.get(), t.old_wheels) == nullptr);
	CHECK(find_card_for(board.get(), t.wheels) == nullptr);
	CHECK(text_of(board.get()).find("No tasks match “old wheels”.") != std::string::npos);
}

TEST_CASE("typing filters in place and the chips keep the query", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-typing"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};
	app.setInternalPath("/tasks");

	const auto board = search_board(db, users);
	board->search_typed_for_test("battery");
	CHECK(find_card_for(board.get(), t.spares) != nullptr);
	CHECK(find_card_for(board.get(), t.wheels) == nullptr);
	CHECK(find_card_for(board.get(), t.pit) == nullptr);
	CHECK(board->search_status_for_test() == "1 task found.");
	CHECK(board->chip_href_for_test("Mine") == app.bookmarkUrl("/tasks/mine/find/battery"));
	CHECK(board->chip_href_for_test("All") == app.bookmarkUrl("/tasks/find/battery"));
	CHECK(app.internalPath() == "/tasks");

	board->search_entered_for_test();
	CHECK(app.internalPath() == "/tasks/find/battery");
}

TEST_CASE("nothing matching says so with the query", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-none"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};

	const auto board = search_board(db, users);
	board->search_typed_for_test("zzz");
	const auto said = text_of(board.get());
	CHECK(said.find("No tasks match “zzz”.") != std::string::npos);
	CHECK(said.find("No tasks match these filters.") == std::string::npos);
	CHECK(anchor_to(*board, "/tasks") != nullptr);
	CHECK(said.find("Show all tasks") != std::string::npos);
	CHECK(board->search_status_for_test() == "0 tasks found.");

	// Another query that finds nothing says its own words.
	board->search_typed_for_test("qqq");
	CHECK(text_of(board.get()).find("No tasks match “qqq”.") != std::string::npos);
	CHECK(text_of(board.get()).find("“zzz”") == std::string::npos);
}

TEST_CASE("emptying the box shows every card again and writes the plain address", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-empty"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};
	app.setInternalPath("/tasks/find/wheels");

	const auto board = search_board(db, users, {tasks::board_filter::all, std::nullopt, "wheels"});
	REQUIRE(find_card_for(board.get(), t.spares) == nullptr);
	board->search_typed_for_test("   ");
	CHECK(find_card_for(board.get(), t.wheels) != nullptr);
	CHECK(find_card_for(board.get(), t.spares) != nullptr);
	CHECK(find_card_for(board.get(), t.pit) != nullptr);
	CHECK(column_empty_text(board.get(), tasks::status::review).empty());
	CHECK(board->search_status_for_test().empty());
	CHECK(board->chip_href_for_test("Mine") == app.bookmarkUrl("/tasks/mine"));

	board->search_entered_for_test();
	CHECK(app.internalPath() == "/tasks");
}

TEST_CASE("a query a browser would rewrite filters in place and leaves the query out of the address",
          "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-dots"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};
	app.setInternalPath("/tasks/mine");

	const auto board = search_board(db, users, {tasks::board_filter::mine, std::nullopt, ""});
	board->search_typed_for_test("wheels/..");
	// "wheels" is the one word: the dots are punctuation.
	CHECK(board->search_status_for_test() == "0 tasks found.");
	CHECK(board->chip_href_for_test("All") == app.bookmarkUrl("/tasks"));
	board->search_entered_for_test();
	CHECK(app.internalPath() == "/tasks/mine");
}

TEST_CASE("a query with no words is no search for what the reader sees", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-no-words"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};
	app.setInternalPath("/tasks");

	SECTION("from the address")
	{
		const auto board = search_board(db, users, {tasks::board_filter::all, std::nullopt, "?"});
		CHECK(find_card_for(board.get(), t.wheels) != nullptr);
		CHECK(find_card_for(board.get(), t.spares) != nullptr);
		CHECK(board->search_status_for_test().empty());
		CHECK(column_empty_text(board.get(), tasks::status::review).empty());
		CHECK(text_of(board.get()).find("No tasks match") == std::string::npos);
		// The text stays in the box and the chips.
		auto* const box = dynamic_cast<Wt::WLineEdit*>(widget_with_id(board.get(), "board-search"));
		REQUIRE(box != nullptr);
		CHECK(box->text().toUTF8() == "?");
		CHECK(board->chip_href_for_test("Mine") == app.bookmarkUrl("/tasks/mine/find/?"));
	}
	SECTION("typed")
	{
		const auto board = search_board(db, users);
		board->search_typed_for_test("& -");
		CHECK(find_card_for(board.get(), t.pit) != nullptr);
		CHECK(board->search_status_for_test().empty());
		CHECK(column_empty_text(board.get(), tasks::status::review).empty());
		board->search_entered_for_test();
		CHECK(app.internalPath() == "/tasks/find/& -");
	}
	SECTION("nothing under the other filters says the filters' sentence")
	{
		const auto board = search_board(db, users, {tasks::board_filter::mine, std::nullopt, "?"});
		const auto said  = text_of(board.get());
		CHECK(said.find("No tasks match these filters.") != std::string::npos);
		CHECK(said.find("No tasks match \xE2\x80\x9C") == std::string::npos);
		CHECK(board->search_status_for_test().empty());
	}
	SECTION("with no other filter nothing is said at all")
	{
		temp_db        empty_file{"board-search-no-words-empty"};
		tasks::task_db empty_db{empty_file.path()};
		auth::user_db  empty_users{empty_file.path()};
		const auto     board = search_board(empty_db, empty_users, {tasks::board_filter::all, std::nullopt, "?"});
		CHECK(text_of(board.get()).find("No tasks match") == std::string::npos);
	}
}

TEST_CASE("typing that leaves the query as it was redraws nothing", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-unchanged"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};

	const auto board = search_board(db, users);
	board->search_typed_for_test("wheels");
	// A mark on the drawn card: a rebuild draws a new one without it (an
	// address alone could be reused by the new card).
	const auto marked = [&] {
		auto* const card = find_card_for(board.get(), t.wheels);
		return card != nullptr && card->objectName() == "drawn-before";
	};
	auto* const card = find_card_for(board.get(), t.wheels);
	REQUIRE(card != nullptr);
	card->setObjectName("drawn-before");
	board->search_typed_for_test("wheels ");
	CHECK(marked());
	board->search_typed_for_test("  wheels");
	CHECK(marked());
	board->search_typed_for_test("wheel");
	CHECK_FALSE(marked());
}

TEST_CASE("a search under Mine or Unassigned keeps both filters", "[board_view][search]")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-chips"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};
	auto                        mine_match = minimal_task("Mount the wheels");
	mine_match.assignee_ids                = {1};
	const auto mounted                     = db.create_task(mine_match, 1);
	auto       mine_other                  = minimal_task("Sweep the shop");
	mine_other.assignee_ids                = {1};
	const auto swept                       = db.create_task(mine_other, 1);

	SECTION("Mine, from the address")
	{
		const auto board = search_board(db, users, {tasks::board_filter::mine, std::nullopt, "wheels"});
		CHECK(find_card_for(board.get(), mounted) != nullptr);
		CHECK(find_card_for(board.get(), swept) == nullptr);
		CHECK(find_card_for(board.get(), t.wheels) == nullptr);
		CHECK(board->search_status_for_test() == "1 task found.");
	}
	SECTION("Mine, typed")
	{
		const auto board = search_board(db, users, {tasks::board_filter::mine, std::nullopt, ""});
		board->search_typed_for_test("sweep");
		CHECK(find_card_for(board.get(), swept) != nullptr);
		CHECK(find_card_for(board.get(), mounted) == nullptr);
		CHECK(board->search_status_for_test() == "1 task found.");
	}
	SECTION("Unassigned, from the address")
	{
		const auto board = search_board(db, users, {tasks::board_filter::unassigned, std::nullopt, "wheels"});
		CHECK(find_card_for(board.get(), t.wheels) != nullptr);
		CHECK(find_card_for(board.get(), t.spares) == nullptr);
		CHECK(find_card_for(board.get(), mounted) == nullptr);
		CHECK(board->search_status_for_test() == "1 task found.");
	}
	SECTION("Unassigned, typed")
	{
		const auto board = search_board(db, users, {tasks::board_filter::unassigned, std::nullopt, ""});
		board->search_typed_for_test("paint");
		CHECK(find_card_for(board.get(), t.pit) != nullptr);
		CHECK(find_card_for(board.get(), t.wheels) == nullptr);
		CHECK(find_card_for(board.get(), swept) == nullptr);
		CHECK(board->search_status_for_test() == "1 task found.");
	}
}

TEST_CASE("live: a tick filters by the typed query and leaves the box alone", "[board_view][search]")
{
	live_board         b{"board-live-search"};
	const search_tasks t{b.db};
	b.app.setInternalPath("/tasks");
	b.open();
	b.board->search_typed_for_test("spares");
	REQUIRE(b.card(t.spares) != nullptr);
	REQUIRE(b.card(t.pit) == nullptr);

	const auto rename = [&](long long id, const std::string& title) {
		const auto           loaded = b.db.find_task(id).value();
		tasks::update_fields edit;
		edit.title = title;
		REQUIRE(b.db.update_task(id, edit, loaded.version, 2).has_value());
	};
	rename(t.pit, "Paint spares bin");
	rename(t.spares, "Pack kit");
	b.tick();

	CHECK(b.card(t.pit) != nullptr);
	CHECK(b.card(t.spares) == nullptr);
	auto* const box = dynamic_cast<Wt::WLineEdit*>(widget_with_id(b.board.get(), "board-search"));
	REQUIRE(box != nullptr);
	CHECK(box->text().toUTF8() == "spares");
	CHECK(b.app.internalPath() == "/tasks");
	CHECK(b.board->search_status_for_test() == "1 task found.");
	CHECK(column_empty_text(b.board.get(), tasks::status::in_progress) == "No matching tasks.");
	CHECK(column_empty_text(b.board.get(), tasks::status::done).empty());

	// A description edit moves no board revision, but a search reads it.
	const auto           loaded = b.db.find_task(t.wheels).value();
	tasks::update_fields edit;
	edit.title       = loaded.title;
	edit.description = "Spares for the drive";
	REQUIRE(b.db.update_task(t.wheels, edit, loaded.version, 2).has_value());
	b.tick();
	CHECK(b.card(t.wheels) != nullptr);
	CHECK(b.board->search_status_for_test() == "2 tasks found.");
}

TEST_CASE("without scripts Search posts to the address", "[board_view][search]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-plain"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};

	const auto  board = search_board(db, users);
	auto* const box   = dynamic_cast<Wt::WLineEdit*>(widget_with_id(board.get(), "board-search"));
	REQUIRE(box != nullptr);
	box->setText("zip  ties ");
	auto* const go = button_with_id(*board, "board-search-submit");
	REQUIRE(go != nullptr);
	go->clicked().emit(Wt::WMouseEvent{});
	// Absolute (the timeline's rule), one space between the words.
	CHECK(board->redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks/find/zip ties")));
	CHECK(board->redirected_for_test().ends_with("tasks/find/zip%20ties"));

	// A query the browser would rewrite goes to the board without it.
	box->setText("a/./b");
	go->clicked().emit(Wt::WMouseEvent{});
	CHECK(board->redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks")));
}

TEST_CASE("without scripts Enter, pressing any button, takes the posted search to the address",
          "[board_view][search]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-plain-enter"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};

	// Enter submits the page's form through its first submit button (the
	// header's mail or bell toggle): the box sees the post as it is read.
	const auto  board = search_board(db, users, {tasks::board_filter::mine, std::nullopt, "wheels"});
	auto* const box   = dynamic_cast<tasks::search_box*>(widget_with_id(board.get(), "board-search"));
	REQUIRE(box != nullptr);

	// The words as drawn: no press of anything else is taken over.
	const Wt::Http::ParameterValues same{"  wheels "};
	box->setFormData({same, {}});
	CHECK(board->redirected_for_test().empty());

	const Wt::Http::ParameterValues typed{" zip  ties"};
	box->setFormData({typed, {}});
	CHECK(board->redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks/mine/find/zip ties")));
}

TEST_CASE("without scripts Apply takes the posted search with it", "[board_view][search]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;
	temp_db                     file{"board-search-plain-apply"};
	tasks::task_db              db{file.path()};
	auth::user_db               users{file.path()};
	const search_tasks          t{db};

	// Enter in the box may press Apply (the form's first submit button), and
	// Wt posts every field with any press: the typed words go with it.
	const auto  board = search_board(db, users);
	auto* const box   = dynamic_cast<Wt::WLineEdit*>(widget_with_id(board.get(), "board-search"));
	REQUIRE(box != nullptr);
	box->setText(" zip  ties");
	auto* const apply = button_with_id(*board, "board-type-apply");
	REQUIRE(apply != nullptr);
	apply->clicked().emit(Wt::WMouseEvent{});
	CHECK(board->redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks/find/zip ties")));

	box->setText("a/../b");
	apply->clicked().emit(Wt::WMouseEvent{});
	CHECK(board->redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks")));
}

TEST_CASE("the New task popup's mark follows its chips: on while anyone is chosen, off once none is")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"new-task-chip-mark"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};
	const auto     ava = users.create_user("ava", "Ava Ng", auth::role::student, auth::actor::system());
	REQUIRE(ava.has_value());

	Wt::WContainerWidget host;
	status_region        status;
	status.attach(&host, "new-task-summary");
	auto* const form = host.addNew<tasks::new_task_form>(
	  tasks::new_task_context{.db           = db,
	                          .users        = users,
	                          .capabilities = auth::capabilities_for(auth::role::coach),
	                          .check        = fixed_actor(auth::capabilities_for(auth::role::coach)),
	                          .viewer_id    = 1},
	  std::nullopt, tasks::new_task_mode::popup, status, tasks::new_task_form::created_fn{});

	form->set_assignee_for_test(ava->user_id, true);
	form->set_assignee_for_test(ava->user_id, false);

	std::stringstream html;
	Wt::WStringStream js;
	host.htmlText(html, js);
	const auto queued   = js.str();
	const auto marked   = queued.rfind("ntrDialog.dirtyFrom('task-title')");
	const auto unmarked = queued.rfind("ntrDialog.undirtyFrom('task-title')");
	INFO(queued);
	REQUIRE(marked != std::string::npos);
	REQUIRE(unmarked != std::string::npos);
	CHECK(unmarked > marked);
}
