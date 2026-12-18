#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "actor_check_fixture.hpp"
#include "tasks/archive_view.hpp"
#include "tasks/search_box.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// Reading link()->internalPath() off the collected anchors, rather than
	// grepping the rendered href — the same reason test_notifications_view
	// and test_board_view both do it this way: WTestEnvironment's rendered
	// href text is not guaranteed to be the literal path string.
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
} // namespace

TEST_CASE("nothing archived renders a real sentence, not an empty list", "[archive_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"archive-view-empty"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	db.create_task(minimal_task("Live task"), 1);

	tasks::archive_view view{db, users, live_actor(), ""};
	const auto          html = render(view);

	CHECK(html.find("No tasks have been archived.") != std::string::npos);
	// And no list at all — an empty <ul> reads as a broken screen to a
	// screen reader, which announces "list, 0 items".
	CHECK(html.find("<ul") == std::string::npos);
}

TEST_CASE("the archive lists archived tasks and only those", "[archive_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"archive-view-list"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	db.create_task(minimal_task("Still live"), 1);
	const auto archived = db.create_task(minimal_task("Retired jig"), 1);
	REQUIRE(db.archive_task(archived, db.find_task(archived).value().version, 1).has_value());

	tasks::archive_view view{db, users, live_actor(), ""};
	const auto          html = render(view);

	CHECK(html.find("Retired jig") != std::string::npos);
	CHECK(html.find("Still live") == std::string::npos);
}

TEST_CASE("every archived task links to its own editor", "[archive_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"archive-view-links"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto archived = db.create_task(minimal_task("Retired jig"), 1);
	REQUIRE(db.archive_task(archived, db.find_task(archived).value().version, 1).has_value());

	tasks::archive_view       view{db, users, live_actor(), ""};
	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(&view, anchors);

	REQUIRE(anchors.size() == 1);
	CHECK(anchors.front()->link().url() == app.bookmarkUrl("/tasks/" + std::to_string(archived)));
	// The anchor's own text is the task title, not "view" or "link" — a
	// screen reader reading the link list out of context needs to hear
	// which task each one goes to.
	CHECK(anchors.front()->text().toUTF8() == "Retired jig");
}

TEST_CASE("an archived task names its assignees", "[archive_view]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"archive-view-assignees"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	const auto member = users.create_user("rivera", "Coach Rivera", auth::role::coach, auth::actor::system());
	REQUIRE(member.has_value());

	auto fields         = minimal_task("Retired jig");
	fields.assignee_ids = {member->user_id};
	const auto archived = db.create_task(fields, 1);
	REQUIRE(db.archive_task(archived, db.find_task(archived).value().version, 1).has_value());

	tasks::archive_view view{db, users, live_actor(), ""};

	CHECK(render(view).find("Coach Rivera") != std::string::npos);
}

TEST_CASE("an assignee whose account is gone is named as such, not dropped", "[archive_view]")
{
	// The tasks module's convention for an id that no longer resolves —
	// notifications_view and comment_thread both say "a removed member"
	// rather than rendering a bare number or silently omitting the row.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	temp_db        file{"archive-view-removed"};
	tasks::task_db db{file.path()};
	auth::user_db  users{file.path()};

	auto fields         = minimal_task("Retired jig");
	fields.assignee_ids = {4242};
	const auto archived = db.create_task(fields, 1);
	REQUIRE(db.archive_task(archived, db.find_task(archived).value().version, 1).has_value());

	tasks::archive_view view{db, users, live_actor(), ""};

	CHECK(render(view).find("a removed member") != std::string::npos);
}

namespace
{
	Wt::WWidget* widget_with_id(Wt::WWidget* root, const std::string& id)
	{
		std::vector<Wt::WWidget*> all;
		collect<Wt::WWidget>(root, all);
		for(auto* const w: all)
		{
			if(w->id() == id)
			{
				return w;
			}
		}
		return nullptr;
	}

	std::string text_with_id(Wt::WWidget* root, const std::string& id)
	{
		auto* const text = dynamic_cast<Wt::WText*>(widget_with_id(root, id));
		return text == nullptr ? std::string{"<none>"} : text->text().toUTF8();
	}

	// Archived in this order, with a pause between, so each has its own
	// archive time: "Pack spares" is created first (the lowest id) and
	// archived last, so only the archive time can put it before "Pack for
	// Regionals". "Battery box" stays live.
	struct archive_search_tasks
	{
		long long spares{0};
		long long regionals{0};
		long long charger{0};
		long long box{0};

		explicit archive_search_tasks(tasks::task_db& db)
		{
			auto spares_task        = minimal_task("Pack spares");
			spares_task.description = "Two sets of batteries, charged.";
			spares                  = db.create_task(spares_task, 1);
			regionals               = db.create_task(minimal_task("Pack for Regionals"), 1);
			const auto list         = db.add_checklist(regionals, "Bag", 1);
			REQUIRE(list.has_value());
			REQUIRE(db.add_items(*list, {"AA batteries"}).has_value());
			charger = db.create_task(minimal_task("Battery charger"), 1);
			box     = db.create_task(minimal_task("Battery box"), 1);

			const auto archive = [&db](long long id) {
				REQUIRE(db.archive_task(id, db.find_task(id).value().version, 1).has_value());
				std::this_thread::sleep_for(std::chrono::milliseconds{20});
			};
			archive(regionals);
			archive(charger);
			archive(spares);
		}
	};
} // namespace

TEST_CASE("the archive's search finds only archived tasks", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-only-archived"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view view{db, users, live_actor(), "battery"};
	const auto          listed = view.listed_for_test();
	CHECK(std::ranges::find(listed, t.box) == listed.end());
	CHECK(render(view).find("Battery box") == std::string::npos);
}

TEST_CASE("results are best first, then most recently archived", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-order"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view view{db, users, live_actor(), "battery"};
	CHECK(view.listed_for_test() == std::vector<long long>{t.charger, t.spares, t.regionals});
	CHECK(view.search_status_for_test() == "3 tasks found.");
}

TEST_CASE("each result says where it matched", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-found"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view view{db, users, live_actor(), "battery"};
	CHECK(text_with_id(&view, "archive-found-" + std::to_string(t.charger)) == "Found in the title.");
	CHECK(text_with_id(&view, "archive-found-" + std::to_string(t.regionals)) == "Found in a checklist.");
	CHECK(text_with_id(&view, "archive-found-" + std::to_string(t.spares)) == "Found in the description.");
	auto* const found = widget_with_id(&view, "archive-found-" + std::to_string(t.charger));
	REQUIRE(found != nullptr);
	CHECK(found->hasStyleClass("archive-found"));
}

TEST_CASE("no match says so with the query", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-none"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view view{db, users, live_actor(), "bearings"};
	CHECK(view.listed_for_test().empty());
	CHECK(text_with_id(&view, "archive-no-match") == "No tasks match \xE2\x80\x9C"
	                                                 "bearings\xE2\x80\x9D.");
	CHECK(view.search_status_for_test() == "0 tasks found.");
	CHECK(render(view).find("<ul") == std::string::npos);
	// Not the empty archive's sentence: there are archived tasks.
	CHECK(widget_with_id(&view, "archive-empty") == nullptr);
}

TEST_CASE("typing filters in place and Enter writes the address", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-typing"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};
	app.setInternalPath("/tasks/archive");

	tasks::archive_view view{db, users, live_actor(), ""};
	auto* const         box = dynamic_cast<Wt::WLineEdit*>(widget_with_id(&view, "archive-search"));
	REQUIRE(box != nullptr);
	CHECK(box->attributeValue("type") == "search");
	CHECK(box->attributeValue("autocomplete") == "off");

	view.search_typed_for_test("battery");
	CHECK(view.listed_for_test() == std::vector<long long>{t.charger, t.spares, t.regionals});
	CHECK(view.search_status_for_test() == "3 tasks found.");
	// Nothing is written per keystroke.
	CHECK(app.internalPath() == "/tasks/archive");

	view.search_entered_for_test();
	CHECK(app.internalPath() == "/tasks/archive/find/battery");

	// A query a browser would rewrite filters but stays out of the address.
	view.search_typed_for_test("charger/..");
	CHECK(view.listed_for_test() == std::vector<long long>{t.charger});
	view.search_entered_for_test();
	CHECK(app.internalPath() == "/tasks/archive");

	// Emptied: the archive as it was, nothing counted.
	view.search_typed_for_test("  ");
	std::vector<long long> board_order;
	for(const auto& task: db.list_archived_tasks())
	{
		board_order.push_back(task.id);
	}
	CHECK(view.listed_for_test() == board_order);
	CHECK(view.search_status_for_test().empty());
}

TEST_CASE("a query with no words keeps the archive as it was", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-no-words"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};
	std::vector<long long>     board_order;
	for(const auto& task: db.list_archived_tasks())
	{
		board_order.push_back(task.id);
	}

	tasks::archive_view view{db, users, live_actor(), "?"};
	CHECK(view.listed_for_test() == board_order);
	CHECK(view.search_status_for_test().empty());
	CHECK(render(view).find("archive-found") == std::string::npos);
	auto* const box = dynamic_cast<Wt::WLineEdit*>(widget_with_id(&view, "archive-search"));
	REQUIRE(box != nullptr);
	CHECK(box->text().toUTF8() == "?");

	view.search_typed_for_test("& -");
	CHECK(view.listed_for_test() == board_order);
	CHECK(view.search_status_for_test().empty());
	CHECK(widget_with_id(&view, "archive-no-match") == nullptr);
}

TEST_CASE("typing that leaves the archive's query as it was redraws nothing", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-unchanged"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view view{db, users, live_actor(), ""};
	view.search_typed_for_test("battery");
	const auto id = "archived-task-" + std::to_string(t.charger);
	// A mark on the drawn row: a redraw draws a new one without it.
	const auto marked = [&] {
		auto* const row = widget_with_id(&view, id);
		return row != nullptr && row->objectName() == "drawn-before";
	};
	auto* const row = widget_with_id(&view, id);
	REQUIRE(row != nullptr);
	row->setObjectName("drawn-before");
	view.search_typed_for_test("battery ");
	CHECK(marked());
	view.search_typed_for_test("batter");
	CHECK_FALSE(marked());
}

TEST_CASE("without a query the list is unchanged", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-plain"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view    view{db, users, live_actor(), ""};
	std::vector<long long> board_order;
	for(const auto& task: db.list_archived_tasks())
	{
		board_order.push_back(task.id);
	}
	CHECK(view.listed_for_test() == board_order);
	CHECK(view.search_status_for_test().empty());
	CHECK(render(view).find("archive-found") == std::string::npos);
}

TEST_CASE("without scripts Search posts to the address", "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-noscript"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view view{db, users, live_actor(), ""};
	auto* const         box = dynamic_cast<Wt::WLineEdit*>(widget_with_id(&view, "archive-search"));
	REQUIRE(box != nullptr);
	box->setText("zip  ties ");
	auto* const go = dynamic_cast<Wt::WPushButton*>(widget_with_id(&view, "archive-search-submit"));
	REQUIRE(go != nullptr);
	go->clicked().emit(Wt::WMouseEvent{});
	CHECK(view.redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks/archive/find/zip ties")));

	box->setText("a/./b");
	go->clicked().emit(Wt::WMouseEvent{});
	CHECK(view.redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks/archive")));
}

TEST_CASE("without scripts Enter, pressing any button, takes the posted search to the address",
          "[archive_view][search]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication           app{env};
	temp_db                    file{"archive-search-noscript-enter"};
	tasks::task_db             db{file.path()};
	auth::user_db              users{file.path()};
	const archive_search_tasks t{db};

	tasks::archive_view view{db, users, live_actor(), "battery"};
	auto* const         box = dynamic_cast<tasks::search_box*>(widget_with_id(&view, "archive-search"));
	REQUIRE(box != nullptr);

	const Wt::Http::ParameterValues same{" battery "};
	box->setFormData({same, {}});
	CHECK(view.redirected_for_test().empty());

	const Wt::Http::ParameterValues typed{" zip  ties"};
	box->setFormData({typed, {}});
	CHECK(view.redirected_for_test() == app.makeAbsoluteUrl(app.bookmarkUrl("/tasks/archive/find/zip ties")));
}
