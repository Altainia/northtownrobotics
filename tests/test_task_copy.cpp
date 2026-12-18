// test_task_copy — task_db::copy_task: a new task made from another in one
// write, holding the parts asked for and a "copied" event naming the source,
// the source untouched.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>
#include <vector>

#include "tasks/task_db.hpp"
#include "tasks_test_fixture.hpp"

namespace
{
	constexpr long long actor = 7;

	struct copy_fixture
	{
		temp_db        db{"task-copy"};
		tasks::task_db store{db.path()};
		long long      mechanical{store.create_type("Mechanical", "#336699").value()};
		long long      source{store.create_task(minimal_task("Pack"), actor)};

		int version(long long id) { return store.find_task(id)->version; }

		// The source as a form would find it: a type, a description, an
		// assignee and dates.
		void fill_source(std::vector<long long> assignees = {8})
		{
			tasks::update_fields f;
			f.title        = "Pack";
			f.description  = "Everything in the crate.";
			f.type_id      = mechanical;
			f.start_date   = Wt::WDate{2026, 12, 1};
			f.end_date     = Wt::WDate{2026, 12, 20};
			f.assignee_ids = std::move(assignees);
			REQUIRE(store.update_task(source, f, version(source), actor).has_value());
		}

		tasks::copy_request request(const std::string& title)
		{
			tasks::copy_request r;
			r.source_id = source;
			r.title     = title;
			return r;
		}

		std::vector<std::string> event_types(long long id)
		{
			std::vector<std::string> out;
			for(const auto& e: store.events_for(id))
			{
				out.push_back(e.event_type);
			}
			return out;
		}

		std::size_t task_count() { return store.list_tasks(true).size(); }

		void raw(const std::string& sql)
		{
			Wt::Dbo::Transaction t{store.session_for_test()};
			store.session_for_test().execute(sql);
			t.commit();
		}

		long long raw_value(const std::string& sql)
		{
			Wt::Dbo::Transaction t{store.session_for_test()};
			const auto           value = store.session_for_test().query<long long>(sql).resultValue();
			t.commit();
			return value;
		}
	};
} // namespace

TEST_CASE("copy: the chosen parts, a created and a copied event, the source untouched", "[task_copy]")
{
	copy_fixture fx;
	fx.fill_source();
	const auto list = fx.store.add_checklist(fx.source, "Parts", actor).value();
	REQUIRE(fx.store.add_items(list, {"bolts"}).has_value());

	const auto source_version   = fx.version(fx.source);
	const auto source_events    = fx.store.events_for(fx.source).size();
	const auto source_checklist = fx.store.checklists_for(fx.source);
	const auto revision         = fx.store.board_revision();

	auto r          = fx.request("Copy of Pack");
	r.status        = tasks::status::in_progress;
	r.type          = true;
	r.description   = false;
	r.checklists    = false;
	const auto made = fx.store.copy_task(r, actor);
	REQUIRE(made.has_value());

	const auto copy = fx.store.find_task(*made);
	REQUIRE(copy.has_value());
	CHECK(copy->title == "Copy of Pack");
	CHECK(copy->task_status == tasks::status::in_progress);
	CHECK(copy->type_id == fx.mechanical);
	CHECK(copy->description.empty());
	CHECK_FALSE(copy->start_date.isValid());
	CHECK_FALSE(copy->end_date.isValid());
	CHECK(copy->assignee_ids.empty());
	CHECK_FALSE(copy->is_archived);
	CHECK(fx.store.checklists_for(*made).empty());

	CHECK(fx.event_types(*made) == std::vector<std::string>{"created", "copied"});
	const auto events = fx.store.events_for(*made);
	REQUIRE(events.back().changes.size() == 1);
	CHECK(events.back().changes.front().field_name == "copied_from");
	CHECK(events.back().changes.front().old_value.empty());
	CHECK(events.back().changes.front().new_value == std::to_string(fx.source));

	CHECK(fx.version(fx.source) == source_version);
	CHECK(fx.store.events_for(fx.source).size() == source_events);
	CHECK(fx.store.checklists_for(fx.source) == source_checklist);
	CHECK(fx.store.board_revision() > revision);
}

TEST_CASE("copy: checklists in order, every item unticked", "[task_copy]")
{
	copy_fixture fx;
	const auto   first  = fx.store.add_checklist(fx.source, "Shopping", actor).value();
	const auto   second = fx.store.add_checklist(fx.source, "Tools", actor).value();
	const auto   items  = fx.store.add_items(first, {"bolts", "nuts"}).value();
	REQUIRE(fx.store.add_items(second, {"wrench"}).has_value());
	REQUIRE(fx.store.set_ticked(items.front(), true, actor).has_value());
	const auto before = fx.store.checklists_for(fx.source);

	const auto made = fx.store.copy_task(fx.request("Again"), actor);
	REQUIRE(made.has_value());

	const auto copied = fx.store.checklists_for(*made);
	REQUIRE(copied.size() == before.size());
	for(std::size_t c = 0; c < copied.size(); ++c)
	{
		CHECK(copied[c].name == before[c].name);
		REQUIRE(copied[c].items.size() == before[c].items.size());
		for(std::size_t i = 0; i < copied[c].items.size(); ++i)
		{
			CHECK(copied[c].items[i].text == before[c].items[i].text);
			CHECK_FALSE(copied[c].items[i].checked);
			CHECK(copied[c].items[i].checked_by == 0);
		}
	}
	CHECK(fx.store.checklists_for(fx.source) == before);
	CHECK(fx.store.checklists_for(fx.source).front().items.front().checked);
}

TEST_CASE("copy: assignees only the eligible ones, blockers only unfinished", "[task_copy]")
{
	copy_fixture fx;
	fx.fill_source({8, 9});
	const auto a = fx.store.create_task(minimal_task("Order bearings"), actor);
	const auto b = fx.store.create_task(minimal_task("Mount motors"), actor);
	REQUIRE(fx.store.add_blocker(fx.source, a, actor).has_value());
	REQUIRE(fx.store.add_blocker(fx.source, b, actor).has_value());
	REQUIRE(fx.store.move_task(b, tasks::status::done, 0, fx.version(b), actor).has_value());
	const auto unread_before = fx.store.unread_count(8);

	auto r               = fx.request("Copy of Pack");
	r.assignees          = true;
	r.blockers           = true;
	r.eligible_assignees = {8};
	const auto made      = fx.store.copy_task(r, actor);
	REQUIRE(made.has_value());

	CHECK(fx.store.find_task(*made)->assignee_ids == std::vector<long long>{8});
	const auto blockers = fx.store.blockers_of(*made);
	REQUIRE(blockers.size() == 1);
	CHECK(blockers.front().id == a);

	const auto types = fx.event_types(*made);
	CHECK(std::ranges::count(types, std::string{"blocker_added"}) == 1);
	CHECK(std::ranges::count(types, std::string{"blocked"}) == 0);
	for(const auto& e: fx.store.events_for(*made))
	{
		if(e.event_type == "blocker_added")
		{
			REQUIRE(e.changes.size() == 1);
			CHECK(e.changes.front().field_name == "blocker");
			CHECK(e.changes.front().old_value.empty());
			CHECK(e.changes.front().new_value == "Order bearings");
		}
	}
	CHECK(fx.store.unread_count(8) == unread_before + 1);
	const auto rows = fx.store.notifications_for(8, true, 0, 0);
	CHECK(std::ranges::count_if(rows, [&](const auto& n) { return n.task_id == *made; }) == 1);
	CHECK(std::ranges::count_if(rows, [&](const auto& n) { return n.task_id == *made && n.kind == "assigned"; }) ==
	      1);
	CHECK(fx.store.find_task(fx.source)->assignee_ids == std::vector<long long>{8, 9});
}

TEST_CASE("copy: copies the source as it is at the write", "[task_copy]")
{
	copy_fixture fx;
	fx.fill_source();
	// The type is deleted and the source archived after a form was drawn.
	REQUIRE(fx.store.delete_type(fx.mechanical));
	REQUIRE(fx.store.archive_task(fx.source, fx.version(fx.source), actor).has_value());

	const auto made = fx.store.copy_task(fx.request("Copy of Pack"), actor);
	REQUIRE(made.has_value());
	const auto copy = fx.store.find_task(*made);
	CHECK_FALSE(copy->is_archived);
	CHECK(copy->type_id == 0);
	CHECK(copy->description == "Everything in the crate.");
	CHECK(fx.store.find_task(fx.source)->is_archived);
}

TEST_CASE("copy: a missing source is not_found and writes nothing", "[task_copy]")
{
	copy_fixture fx;
	const auto   count    = fx.task_count();
	const auto   revision = fx.store.board_revision();
	auto         r        = fx.request("Copy");
	r.source_id           = 999;
	CHECK(fx.store.copy_task(r, actor).error() == tasks::task_error::not_found);
	CHECK(fx.task_count() == count);
	CHECK(fx.store.board_revision() == revision);

	const auto gone = fx.store.create_task(minimal_task("Gone"), actor);
	{
		Wt::Dbo::Transaction t{fx.store.session_for_test()};
		fx.store.session_for_test().execute("delete from task where id = ?").bind(gone);
		t.commit();
	}
	const auto after_delete = fx.store.board_revision();
	r.source_id             = gone;
	CHECK(fx.store.copy_task(r, actor).error() == tasks::task_error::not_found);
	CHECK(fx.task_count() == count);
	CHECK(fx.store.board_revision() == after_delete);
}

TEST_CASE("copy: a review task is refused", "[task_copy]")
{
	copy_fixture fx;
	const auto   review =
	  fx.store.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", actor, {actor});
	REQUIRE(review.has_value());
	const auto count = fx.task_count();
	auto       r     = fx.request("Copy of the review");
	r.source_id      = review->id;
	CHECK(fx.store.copy_task(r, actor).error() == tasks::task_error::review_locked);
	CHECK(fx.task_count() == count);
}

TEST_CASE("copy: the creator and the copied assignees watch it, and nobody is told it was copied", "[task_copy]")
{
	copy_fixture fx;
	fx.fill_source();
	// A watch row already standing for the id the copy will be given, written
	// some other way: the "copied" event finds a watcher inside its own
	// write, so only notifies_watchers' skip by name keeps it from telling 9.
	const auto next_id = fx.raw_value("select seq from sqlite_sequence where name = 'task'") + 1;
	fx.raw("insert into task_watch (version, user_id, task_id, is_watching) values (0, 9, " +
	       std::to_string(next_id) + ", 1)");

	auto r               = fx.request("Copy of Pack");
	r.assignees          = true;
	r.eligible_assignees = {8};
	const auto made      = fx.store.copy_task(r, actor);
	REQUIRE(made.has_value());
	REQUIRE(*made == next_id);

	const auto watchers = fx.store.watchers_of(*made);
	CHECK(std::ranges::contains(watchers, actor));
	CHECK(std::ranges::contains(watchers, 8LL));
	CHECK(std::ranges::contains(watchers, 9LL));
	for(const long long user: {8LL, 9LL, actor})
	{
		for(const auto& n: fx.store.notifications_for(user, true, 0, 0))
		{
			CHECK((n.task_id != *made || n.kind == "assigned"));
		}
	}
	CHECK(fx.store.unread_count(9) == 0);
}

TEST_CASE("copy: a watch that fails after the commit still answers the copy", "[task_copy]")
{
	copy_fixture fx;
	fx.fill_source();
	fx.raw("create trigger refuse_watch before insert on task_watch begin select raise(abort, 'refused'); end");
	const auto count = fx.task_count();

	auto r               = fx.request("Copy of Pack");
	r.assignees          = true;
	r.eligible_assignees = {8};
	const auto made      = fx.store.copy_task(r, actor);
	REQUIRE(made.has_value());
	CHECK(fx.task_count() == count + 1);
	CHECK(fx.store.find_task(*made)->assignee_ids == std::vector<long long>{8});
	CHECK(fx.store.watchers_of(*made).empty());
}

TEST_CASE("copy: a source past the checklist limit is refused after the write and leaves nothing", "[task_copy]")
{
	copy_fixture fx;
	for(int c = 0; c < 20; ++c)
	{
		REQUIRE(fx.store.add_checklist(fx.source, "List " + std::to_string(c), actor).has_value());
	}
	fx.raw("insert into task_checklist (version, task_id, name, sort_order) values (0, " +
	       std::to_string(fx.source) + ", 'One too many', 20)");
	const auto count      = fx.task_count();
	const auto events     = fx.raw_value("select count(*) from task_event");
	const auto checklists = fx.raw_value("select count(*) from task_checklist");
	const auto revision   = fx.store.board_revision();

	CHECK(fx.store.copy_task(fx.request("Too many"), actor).error() == tasks::task_error::failed);
	CHECK(fx.task_count() == count);
	CHECK(fx.raw_value("select count(*) from task_event") == events);
	CHECK(fx.raw_value("select count(*) from task_checklist") == checklists);
	CHECK(fx.store.board_revision() == revision);

	// The session kept nothing queued: the next write is only its own.
	const auto next = fx.store.create_task(minimal_task("Next"), actor);
	CHECK(fx.task_count() == count + 1);
	CHECK(fx.store.find_task(next)->title == "Next");
}

TEST_CASE("copy: inside an open transaction it refuses and writes nothing", "[task_copy]")
{
	copy_fixture fx;
	const auto   count = fx.task_count();
	{
		tasks::task_db::transaction_scope scope{fx.store};
		CHECK(fx.store.copy_task(fx.request("Copy"), actor).error() == tasks::task_error::nested_transaction);
	}
	CHECK(fx.task_count() == count);
}

TEST_CASE("copy: twenty full checklists come across in one write", "[task_copy]")
{
	copy_fixture             fx;
	std::vector<std::string> lines;
	for(int i = 0; i < 200; ++i)
	{
		lines.push_back("item " + std::to_string(i));
	}
	for(int c = 0; c < 20; ++c)
	{
		const auto list = fx.store.add_checklist(fx.source, "List " + std::to_string(c), actor).value();
		const auto ids  = fx.store.add_items(list, lines).value();
		REQUIRE(fx.store.set_ticked(ids.front(), true, actor).has_value());
	}

	const auto made = fx.store.copy_task(fx.request("Big copy"), actor);
	REQUIRE(made.has_value());
	const auto copied = fx.store.checklists_for(*made);
	REQUIRE(copied.size() == 20);
	for(const auto& c: copied)
	{
		REQUIRE(c.items.size() == 200);
		CHECK(c.done() == 0);
	}
}
