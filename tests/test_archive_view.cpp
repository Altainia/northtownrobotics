#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "actor_check_fixture.hpp"
#include "tasks/archive_view.hpp"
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
