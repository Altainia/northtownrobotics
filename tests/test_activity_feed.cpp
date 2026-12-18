#include <Wt/WDateTime.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>
#include <vector>

#include "auth/display_name.hpp"
#include "tasks/activity_feed.hpp"

namespace
{
	using namespace std::chrono_literals;

	Wt::WDateTime at(int y, int mo, int d, int h, int mi, int s = 0)
	{
		return Wt::WDateTime{Wt::WDate{y, mo, d}, Wt::WTime{h, mi, s}};
	}

	tasks::task_event_entry event(std::string type, std::vector<tasks::field_change_entry> changes = {},
	                              long long actor = 1, Wt::WDateTime when = at(2026, 11, 19, 12, 20))
	{
		tasks::task_event_entry e;
		e.id          = 1;
		e.task_id     = 1;
		e.actor_id    = actor;
		e.event_type  = std::move(type);
		e.occurred_at = when;
		e.changes     = std::move(changes);
		return e;
	}

	// 1 Ben Tarrow, 2 Jun Lark; anything else has gone.
	std::string name_of(long long id)
	{
		if(id == 1)
			return "Ben Tarrow";
		if(id == 2)
			return "Jun Lark";
		return std::string{auth::removed_member_name};
	}

	std::string type_of(long long id)
	{
		if(id == 0)
			return "No type";
		if(id == 3)
			return "Programming";
		if(id == 5)
			return "Mechanical";
		return "a deleted type";
	}

	const display::date_format month_12h{display::date_order::month_first, false};
	const display::date_format day_24h{display::date_order::day_first, true};

	std::string describe(const tasks::task_event_entry& e, const display::date_format& f = month_12h)
	{
		return tasks::describe_event(e, name_of, f, type_of);
	}
} // namespace

TEST_CASE("activity is oldest first", "[activity_feed]")
{
	std::vector<tasks::task_event_entry> events{event("created", {}, 1, at(2026, 11, 1, 9, 0)),
	                                            event("moved", {}, 1, at(2026, 11, 3, 9, 0))};
	tasks::comment_entry                 c;
	c.id         = 7;
	c.author_id  = 2;
	c.created_at = at(2026, 11, 2, 9, 0);
	tasks::attachment_entry a;
	a.id          = 4;
	a.uploader_id = 1;
	a.created_at  = at(2026, 11, 4, 9, 0);

	const auto items = tasks::build_activity(events, {c}, {a});
	REQUIRE(items.size() == 4);
	CHECK(items[0].kind == tasks::activity_item::event);
	CHECK(items[0].index == 0);
	CHECK(items[1].kind == tasks::activity_item::comment);
	CHECK(items[1].actor_id == 2);
	CHECK(items[2].kind == tasks::activity_item::event);
	CHECK(items[2].index == 1);
	CHECK(items[3].kind == tasks::activity_item::attachment);
	CHECK(items[3].actor_id == 1);
	CHECK(items[3].at == at(2026, 11, 4, 9, 0));
}

TEST_CASE("within one instant: event, then comment, then attachment; each kind in its own order",
          "[activity_feed]")
{
	const auto           same = at(2026, 11, 19, 12, 35);
	tasks::comment_entry c1;
	c1.id         = 1;
	c1.created_at = same;
	tasks::comment_entry c2;
	c2.id         = 2;
	c2.created_at = same;
	tasks::attachment_entry a;
	a.created_at = same;

	// Given attachment-first and comment-first, as a sort that ignored the
	// tie-break would leave them.
	const auto items =
	  tasks::build_activity({event("blocker_added", {}, 1, same), event("edited", {}, 1, same)}, {c1, c2}, {a});
	REQUIRE(items.size() == 5);
	CHECK(items[0].kind == tasks::activity_item::event);
	CHECK(items[0].index == 0);
	CHECK(items[1].kind == tasks::activity_item::event);
	CHECK(items[1].index == 1);
	CHECK(items[2].kind == tasks::activity_item::comment);
	CHECK(items[2].index == 0);
	CHECK(items[3].kind == tasks::activity_item::comment);
	CHECK(items[3].index == 1);
	CHECK(items[4].kind == tasks::activity_item::attachment);
}

TEST_CASE("nothing at all is no activity", "[activity_feed]")
{
	CHECK(tasks::build_activity({}, {}, {}).empty());
}

TEST_CASE("each event reads as a sentence", "[activity_feed]")
{
	CHECK(describe(event("created")) == "created this task");
	CHECK(describe(event("moved", {{"status", "todo", "in_progress"}})) == "moved this to In progress");
	CHECK(describe(event("moved")) == "reordered this in its column");
	CHECK(describe(event("archived")) == "archived this task");
	CHECK(describe(event("unarchived")) == "restored this task from the archive");
	CHECK(describe(event("assignee_purged", {}, 0)) == "removed a departed member from the assignees");
	CHECK(describe(event("attachment_removed", {{"attachment", "photo.jpg", ""}})) ==
	      "removed the attachment photo.jpg");
	CHECK(describe(event("attachment_removed", {{"attachment", "photo.jpg", ""}, {"reason", "", "A face"}})) ==
	      "removed the attachment photo.jpg, giving the reason \xE2\x80\x9C"
	      "A face\xE2\x80\x9D");
	CHECK(describe(event("blocker_added", {{"blocker", "", "Order swerve module bearings"}})) ==
	      "added blocker Order swerve module bearings");
	CHECK(describe(event("blocker_removed", {{"blocker", "Order swerve module bearings", ""}})) ==
	      "removed blocker Order swerve module bearings");
	CHECK(describe(event("blocked", {{"blocker", "", "Mount the new camera"}})) ==
	      "blocked this: Mount the new camera is not finished");
	CHECK(describe(event("unblocked", {{"blocker", "Mount the new camera", ""}})) ==
	      "unblocked this: Mount the new camera no longer blocks it");
	CHECK(describe(event("edited")) == "edited this task");
	// Unknown: the stored token, as it is.
	CHECK(describe(event("teleported")) == "teleported");
}

TEST_CASE("an edit says what it changed, field by field", "[activity_feed]")
{
	CHECK(describe(event("edited", {{"title", "Old name", "New name"}})) ==
	      "renamed this from \xE2\x80\x9COld name\xE2\x80\x9D to \xE2\x80\x9CNew name\xE2\x80\x9D");
	CHECK(describe(event("edited", {{"description", "a", "b"}})) == "edited the description");
	CHECK(describe(event("edited", {{"type_id", "3", "5"}})) == "changed the type from Programming to Mechanical");
	CHECK(describe(event("edited", {{"type_id", "0", "3"}})) == "set the type to Programming");
	CHECK(describe(event("edited", {{"type_id", "3", "0"}})) == "removed the type Programming");
	CHECK(describe(event("edited", {{"end_date", "2026-11-20", "2026-11-23"}})) ==
	      "changed the end date from Nov 20 to Nov 23");
	CHECK(describe(event("edited", {{"start_date", "", "2026-11-09"}})) == "set the start date to Nov 9");
	CHECK(describe(event("edited", {{"start_date", "2026-11-09", ""}})) == "removed the start date");
	CHECK(describe(event("edited", {{"assignees", "", "2"}})) == "assigned Jun Lark");
	CHECK(describe(event("edited", {{"assignees", "1,2", "1"}})) == "unassigned Jun Lark");
	CHECK(describe(event("edited", {{"assignees", "1", "2,9"}})) ==
	      "assigned Jun Lark and a removed member, and unassigned Ben Tarrow");
	CHECK(describe(event("edited", {{"title", "A", "B"}, {"end_date", "", "2026-12-01"}})) ==
	      "renamed this from \xE2\x80\x9C"
	      "A\xE2\x80\x9D to \xE2\x80\x9C"
	      "B\xE2\x80\x9D, and set the end date to Dec 1");
}

TEST_CASE("a date in an event is in the reader's order, the year only when it differs", "[activity_feed]")
{
	const auto e = event("edited", {{"end_date", "2026-11-20", "2027-01-08"}});
	CHECK(describe(e, month_12h) == "changed the end date from Nov 20 to Jan 8, 2027");
	CHECK(describe(e, day_24h) == "changed the end date from 20 Nov to 8 Jan 2027");
}

TEST_CASE("a removed account is named as removed, never by a stored name", "[activity_feed]")
{
	CHECK(describe(event("edited", {{"assignees", "", "9"}})) == "assigned a removed member");
	CHECK(tasks::activity_actor(9, name_of) == auth::removed_member_name);
	CHECK(tasks::activity_actor(1, name_of) == "Ben Tarrow");
	CHECK(tasks::activity_actor(0, name_of) == "The site");
}

TEST_CASE("a time is in the reader's order and clock", "[activity_feed]")
{
	const auto when = at(2026, 11, 19, 17, 5);
	CHECK(tasks::activity_time(when, month_12h, nullptr, std::chrono::year{2026}) == "Nov 19, 5:05 pm");
	CHECK(tasks::activity_time(when, day_24h, nullptr, std::chrono::year{2026}) == "19 Nov, 17:05");
	CHECK(tasks::activity_time(when, month_12h, nullptr, std::chrono::year{2027}) == "Nov 19, 2026, 5:05 pm");
	CHECK(tasks::activity_time(when, day_24h, nullptr, std::chrono::year{2027}) == "19 Nov 2026, 17:05");
}

TEST_CASE("a time is the team's local time", "[activity_feed]")
{
	// 01:30 UTC on 20 November is 20:30 on the 19th in New York.
	const auto* const zone = std::chrono::locate_zone("America/New_York");
	CHECK(tasks::activity_time(at(2026, 11, 20, 1, 30), month_12h, zone, std::chrono::year{2026}) ==
	      "Nov 19, 8:30 pm");
}

TEST_CASE("a checklist added, renamed or deleted is described with its name", "[activity_feed]")
{
	CHECK(describe(event("checklist_added", {{"checklist", "", "Shopping"}})) == "added the checklist Shopping");
	CHECK(describe(event("checklist_renamed", {{"checklist", "Shopping", "Spares"}})) ==
	      "renamed the checklist Shopping to Spares");
}

TEST_CASE("a deleted checklist says how many items went with it", "[activity_feed]")
{
	CHECK(describe(event("checklist_deleted", {{"checklist", "Shopping", ""}, {"items", "8", ""}})) ==
	      "deleted the checklist Shopping (8 items)");
	CHECK(describe(event("checklist_deleted", {{"checklist", "Shopping", ""}, {"items", "1", ""}})) ==
	      "deleted the checklist Shopping (1 item)");
}

TEST_CASE("a deleted empty checklist names no count", "[activity_feed]")
{
	CHECK(describe(event("checklist_deleted", {{"checklist", "Shopping", ""}, {"items", "0", ""}})) ==
	      "deleted the checklist Shopping");
}

TEST_CASE("a checklist event without its name says a checklist", "[activity_feed]")
{
	CHECK(describe(event("checklist_added")) == "added a checklist");
	CHECK(describe(event("checklist_renamed")) == "renamed a checklist");
	CHECK(describe(event("checklist_deleted")) == "deleted a checklist");
}

TEST_CASE("activity: a copy names the task it was copied from", "[activity_feed]")
{
	const auto copied = event("copied", {{"copied_from", "", "12"}});
	CHECK(describe(copied) == "copied this from #12");
	CHECK(tasks::copied_from_of(copied) == 12);

	const auto unreadable = event("copied", {{"copied_from", "", "twelve"}});
	CHECK(describe(unreadable) == "copied this from another task");
	CHECK(tasks::copied_from_of(unreadable) == 0);
	CHECK(describe(event("copied")) == "copied this from another task");
	CHECK(tasks::copied_from_of(event("copied")) == 0);
	CHECK(tasks::copied_from_of(event("created", {{"copied_from", "", "12"}})) == 0);
}
