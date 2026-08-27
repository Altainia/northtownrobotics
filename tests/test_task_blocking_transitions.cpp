#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	struct transition_fixture
	{
		temp_db        db{"task-blocking-transitions"};
		tasks::task_db store{db.path()};

		static constexpr long long actor = 7;

		long long a{0}; // blocked
		long long b{0}; // blocker

		transition_fixture()
		{
			a = store.create_task(minimal_task("Wire the intake"), actor);
			b = store.create_task(minimal_task("Print the bracket"), actor);
			REQUIRE(store.add_blocker(a, b, actor).has_value());
		}

		void move_to(long long id, tasks::status where)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			REQUIRE(store.move_task(id, where, 0, now->version, actor).has_value());
		}

		void archive(long long id)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			REQUIRE(store.archive_task(id, now->version, actor, std::nullopt).has_value());
		}

		void unarchive(long long id)
		{
			const auto now = store.find_task(id);
			REQUIRE(now.has_value());
			REQUIRE(store.unarchive_task(id, now->version, actor).has_value());
		}

		// Every event of one type on one task, oldest first. The assertion
		// these tests actually make is about COUNT and ORDER, so a filtered
		// list beats a "contains" check: an unblocked written twice is a
		// duplicate notification, and "contains" would call that correct.
		std::vector<tasks::task_event_entry> events_of(long long task_id, const std::string& type)
		{
			std::vector<tasks::task_event_entry> out;
			for(const auto& e: store.events_for(task_id))
			{
				if(e.event_type == type)
				{
					out.push_back(e);
				}
			}
			return out;
		}
	};
} // namespace

TEST_CASE("adding the first blocker records blocker_added and blocked", "[task_transitions]")
{
	transition_fixture f;

	const auto added = f.events_of(f.a, "blocker_added");
	REQUIRE(added.size() == 1);
	REQUIRE(added[0].changes.size() == 1);
	REQUIRE(added[0].changes[0].field_name == "blocker");
	REQUIRE(added[0].changes[0].new_value == "Print the bracket");

	const auto blocked = f.events_of(f.a, "blocked");
	REQUIRE(blocked.size() == 1);
	REQUIRE(blocked[0].changes[0].new_value == "Print the bracket");
}

TEST_CASE("a second blocker records blocker_added but not a second blocked",
          "[task_transitions]")
{
	transition_fixture f;
	const auto c = f.store.create_task(minimal_task("Order the belts"), transition_fixture::actor);
	REQUIRE(f.store.add_blocker(f.a, c, transition_fixture::actor).has_value());

	REQUIRE(f.events_of(f.a, "blocker_added").size() == 2);
	REQUIRE(f.events_of(f.a, "blocked").size() == 1);
}

TEST_CASE("moving the blocker to Done unblocks the dependent", "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::done);

	const auto unblocked = f.events_of(f.a, "unblocked");
	REQUIRE(unblocked.size() == 1);
	REQUIRE(unblocked[0].changes.size() == 1);
	REQUIRE(unblocked[0].changes[0].field_name == "blocker");
	REQUIRE(unblocked[0].changes[0].old_value == "Print the bracket");
	REQUIRE(unblocked[0].actor_id == transition_fixture::actor);
}

TEST_CASE("moving the blocker back out of Done re-blocks the dependent", "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::done);
	f.move_to(f.b, tasks::status::in_progress);

	REQUIRE(f.events_of(f.a, "unblocked").size() == 1);
	REQUIRE(f.events_of(f.a, "blocked").size() == 2); // the add, then the reopen
}

TEST_CASE("archiving the blocker unblocks, unarchiving re-blocks", "[task_transitions]")
{
	transition_fixture f;
	f.archive(f.b);
	REQUIRE(f.events_of(f.a, "unblocked").size() == 1);

	f.unarchive(f.b);
	REQUIRE(f.events_of(f.a, "blocked").size() == 2);
}

TEST_CASE("moving a blocker between two unfinished columns changes nothing",
          "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::in_progress);
	f.move_to(f.b, tasks::status::review);

	REQUIRE(f.events_of(f.a, "unblocked").empty());
	REQUIRE(f.events_of(f.a, "blocked").size() == 1);
}

TEST_CASE("removing the last blocker records blocker_removed and unblocked",
          "[task_transitions]")
{
	transition_fixture f;
	REQUIRE(f.store.remove_blocker(f.a, f.b, transition_fixture::actor).has_value());

	REQUIRE(f.events_of(f.a, "blocker_removed").size() == 1);
	const auto unblocked = f.events_of(f.a, "unblocked");
	REQUIRE(unblocked.size() == 1);
	REQUIRE(unblocked[0].changes[0].old_value == "Print the bracket");
}

TEST_CASE("removing one of two blockers records no unblocked", "[task_transitions]")
{
	transition_fixture f;
	const auto c = f.store.create_task(minimal_task("Order the belts"), transition_fixture::actor);
	REQUIRE(f.store.add_blocker(f.a, c, transition_fixture::actor).has_value());

	REQUIRE(f.store.remove_blocker(f.a, f.b, transition_fixture::actor).has_value());

	REQUIRE(f.events_of(f.a, "blocker_removed").size() == 1);
	REQUIRE(f.events_of(f.a, "unblocked").empty());
}

TEST_CASE("an archived dependent gets no transition events", "[task_transitions]")
{
	transition_fixture f;
	f.archive(f.a); // the BLOCKED one is frozen
	const auto before = f.events_of(f.a, "unblocked").size();

	f.move_to(f.b, tasks::status::done);

	REQUIRE(f.events_of(f.a, "unblocked").size() == before);
}

TEST_CASE("the blocker's own timeline records nothing about blocking",
          "[task_transitions]")
{
	transition_fixture f;
	f.move_to(f.b, tasks::status::done);

	REQUIRE(f.events_of(f.b, "blocker_added").empty());
	REQUIRE(f.events_of(f.b, "blocked").empty());
	REQUIRE(f.events_of(f.b, "unblocked").empty());
}
