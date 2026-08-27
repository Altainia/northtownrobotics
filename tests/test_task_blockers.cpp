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
