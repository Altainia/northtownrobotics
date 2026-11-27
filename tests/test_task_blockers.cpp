#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	// One database, one actor, and the three tasks nearly every case below
	// needs. Blocking is a relation between tasks, so a fixture with fewer
	// than three cannot express a chain.
	struct blocker_fixture
	{
		temp_db        db{"task-blockers"};
		tasks::task_db store{db.path()};

		static constexpr long long actor = 7;

		long long a{0}; // the blocked one, in most cases
		long long b{0};
		long long c{0};

		blocker_fixture()
		{
			a = store.create_task(minimal_task("Wire the intake"), actor);
			b = store.create_task(minimal_task("Print the bracket"), actor);
			c = store.create_task(minimal_task("Order the belts"), actor);
			REQUIRE(a != 0);
			REQUIRE(b != 0);
			REQUIRE(c != 0);
		}

		// move_task needs the current version, and every case here moves a
		// task it has just read.
		void move_to(long long id, tasks::status where)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			const auto moved = store.move_task(id, where, 0, now->version, actor);
			REQUIRE(moved.has_value());
		}

		void archive(long long id)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			const auto done = store.archive_task(id, now->version, actor, std::nullopt);
			REQUIRE(done.has_value());
		}
	};
} // namespace

TEST_CASE("a task with no links has no blockers", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.blockers_of(f.a).empty());
	REQUIRE(f.store.live_blockers().empty());
}

TEST_CASE("blockers_of reports the blocker's title and state", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto listed = f.store.blockers_of(f.a);
	REQUIRE(listed.size() == 1);
	REQUIRE(listed[0].id == f.b);
	REQUIRE(listed[0].title == "Print the bracket");
	REQUIRE(listed[0].task_status == tasks::status::todo);
	REQUIRE(listed[0].is_archived == false);
	REQUIRE(listed[0].satisfied() == false);
}

TEST_CASE("live_blockers keys only tasks that are actually blocked", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto live = f.store.live_blockers();
	REQUIRE(live.size() == 1);
	REQUIRE(live.at(f.a) == std::vector<long long>{f.b});
	REQUIRE(live.count(f.b) == 0);
}

TEST_CASE("a Done blocker drops out of live_blockers but stays in blockers_of",
          "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.move_to(f.b, tasks::status::done);

	REQUIRE(f.store.live_blockers().empty());

	const auto listed = f.store.blockers_of(f.a);
	REQUIRE(listed.size() == 1);
	REQUIRE(listed[0].satisfied() == true);
}

TEST_CASE("an archived blocker drops out of live_blockers but stays in blockers_of",
          "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.archive(f.b);

	REQUIRE(f.store.live_blockers().empty());

	const auto listed = f.store.blockers_of(f.a);
	REQUIRE(listed.size() == 1);
	REQUIRE(listed[0].is_archived == true);
	REQUIRE(listed[0].satisfied() == true);
}

TEST_CASE("one task can have several blockers, and one blocker several tasks",
          "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	REQUIRE(f.store.add_blocker(f.a, f.c, blocker_fixture::actor).has_value());

	const auto extra = f.store.create_task(minimal_task("Cut the plate"), blocker_fixture::actor);
	REQUIRE(f.store.add_blocker(extra, f.b, blocker_fixture::actor).has_value());

	const auto live = f.store.live_blockers();
	REQUIRE(live.at(f.a).size() == 2);
	REQUIRE(live.at(extra) == std::vector<long long>{f.b});
}

TEST_CASE("a task cannot block itself", "[task_blockers]")
{
	blocker_fixture f;
	const auto added = f.store.add_blocker(f.a, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::blocker_self);
	REQUIRE(f.store.blockers_of(f.a).empty());
}

TEST_CASE("the same link cannot be added twice", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto again = f.store.add_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(again.has_value());
	REQUIRE(again.error() == tasks::task_error::blocker_exists);
	REQUIRE(f.store.blockers_of(f.a).size() == 1);
}

TEST_CASE("a Done task cannot be added as a blocker", "[task_blockers]")
{
	blocker_fixture f;
	f.move_to(f.b, tasks::status::done);

	const auto added = f.store.add_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::blocker_satisfied);
}

TEST_CASE("an archived task cannot be added as a blocker", "[task_blockers]")
{
	blocker_fixture f;
	f.archive(f.b);

	const auto added = f.store.add_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::blocker_satisfied);
}

TEST_CASE("an archived task's own links are frozen", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.archive(f.a);

	const auto added = f.store.add_blocker(f.a, f.c, blocker_fixture::actor);
	REQUIRE_FALSE(added.has_value());
	REQUIRE(added.error() == tasks::task_error::archived);

	const auto removed = f.store.remove_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(removed.has_value());
	REQUIRE(removed.error() == tasks::task_error::archived);
}

TEST_CASE("a link whose blocker was archived can still be removed", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	f.archive(f.b);

	REQUIRE(f.store.remove_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	REQUIRE(f.store.blockers_of(f.a).empty());
}

TEST_CASE("a direct cycle is refused", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());

	const auto back = f.store.add_blocker(f.b, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(back.has_value());
	REQUIRE(back.error() == tasks::task_error::blocker_cycle);
}

TEST_CASE("a three-link cycle is refused", "[task_blockers]")
{
	blocker_fixture f;
	// b blocks a, c blocks b. Closing the loop means a blocking c.
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	REQUIRE(f.store.add_blocker(f.b, f.c, blocker_fixture::actor).has_value());

	const auto close = f.store.add_blocker(f.c, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(close.has_value());
	REQUIRE(close.error() == tasks::task_error::blocker_cycle);
}

TEST_CASE("the cycle walk follows satisfied links too", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, f.b, blocker_fixture::actor).has_value());
	// b is finished, so the link is satisfied -- but it is still an edge, and
	// reopening b would close the loop for real.
	f.move_to(f.b, tasks::status::done);

	const auto back = f.store.add_blocker(f.b, f.a, blocker_fixture::actor);
	REQUIRE_FALSE(back.has_value());
	REQUIRE(back.error() == tasks::task_error::blocker_cycle);
}

TEST_CASE("a missing task is not found", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.a, 999999, blocker_fixture::actor).error() ==
	        tasks::task_error::not_found);
	REQUIRE(f.store.add_blocker(999999, f.a, blocker_fixture::actor).error() ==
	        tasks::task_error::not_found);
}

TEST_CASE("removing a link that is not there is not found", "[task_blockers]")
{
	blocker_fixture f;
	const auto removed = f.store.remove_blocker(f.a, f.b, blocker_fixture::actor);
	REQUIRE_FALSE(removed.has_value());
	REQUIRE(removed.error() == tasks::task_error::not_found);
}

TEST_CASE("holding_up counts each live dependent of a blocker", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.holding_up().empty());

	REQUIRE(f.store.add_blocker(f.b, f.a, f.actor).has_value());
	REQUIRE(f.store.add_blocker(f.c, f.a, f.actor).has_value());

	const auto both = f.store.holding_up();
	REQUIRE(both.size() == 1);
	CHECK(both.at(f.a) == 2);

	f.archive(f.b);
	const auto one = f.store.holding_up();
	REQUIRE(one.size() == 1);
	CHECK(one.at(f.a) == 1);

	f.move_to(f.a, tasks::status::done);
	CHECK(f.store.holding_up().empty());
}

TEST_CASE("holding_up on a chain counts each link once", "[task_blockers]")
{
	blocker_fixture f;
	REQUIRE(f.store.add_blocker(f.b, f.a, f.actor).has_value()); // a holds up b
	REQUIRE(f.store.add_blocker(f.c, f.b, f.actor).has_value()); // b holds up c

	const auto held = f.store.holding_up();
	REQUIRE(held.size() == 2);
	CHECK(held.at(f.a) == 1);
	CHECK(held.at(f.b) == 1);
	CHECK(held.count(f.c) == 0);
}

TEST_CASE("the blocker and holding-up marks are worded by count", "[task_blockers]")
{
	CHECK(tasks::blocker_mark(1) == "1 blocker");
	CHECK(tasks::blocker_mark(3) == "3 blockers");
	CHECK(tasks::holding_up_mark(1) == "Holding up 1 task");
	CHECK(tasks::holding_up_mark(2) == "Holding up 2 tasks");
}
