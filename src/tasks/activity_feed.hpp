#pragma once

// The task page's Activity: what happened to a task, in words, merged with
// its comments and attachments into one list in time order. This half is
// pure (no widgets, no database): the merge and the wording. comment_thread
// renders it.

#include <Wt/WDateTime.h>

#include <chrono>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "display/date_format.hpp"
#include "tasks/task.hpp"

namespace tasks
{
	// A person's name for an id: auth::display_name_for in production, so an
	// id that no longer resolves reads auth::removed_member_name.
	using name_fn = std::function<std::string(long long)>;
	// A task type's name for an id, as it is called now; 0 is no type.
	using type_name_fn = std::function<std::string(long long)>;

	struct activity_item
	{
		enum kind
		{
			comment,
			event,
			attachment,
		} kind;
		Wt::WDateTime at;
		long long     actor_id{0};
		// Where the item came from: an index into the events, comments or
		// attachments vector build_activity was given, by `kind`.
		std::size_t index{0};
	};

	// Oldest first. Within one instant an event comes before a comment, and a
	// comment before an attachment; within one kind, the order given (each
	// list arrives oldest first, by id).
	std::vector<activity_item> build_activity(const std::vector<task_event_entry>& events,
	                                          const std::vector<comment_entry>&    comments,
	                                          const std::vector<attachment_entry>& attachments);

	// What the actor did, as the rest of a sentence that starts with their
	// name: "created this task", "moved this to In progress", "added blocker
	// Order swerve module bearings", "changed the end date from Nov 20 to Nov
	// 23", "assigned Jun Lark". Dates are in the reader's order, the year
	// named only when it is not the year the event happened in. A token this
	// does not know is given back as it is stored: it is at least the truth.
	std::string describe_event(const task_event_entry& event, const name_fn& name_of,
	                           const display::date_format& formats = {}, const type_name_fn& type_name = {});

	// The task a "copied" event names as its source (the change
	// {"copied_from", "", "<id>"}, read with detail::positive_id's
	// strictness); 0 for any other event or an id that does not read.
	// describe_event words it "copied this from #12", or "copied this from
	// another task" when this is 0.
	long long copied_from_of(const task_event_entry& event);

	// Who did it, for the start of that sentence. Actor 0 is the site itself
	// (a departed member's assignments cleared when the account was removed).
	std::string activity_actor(long long actor_id, const name_fn& name_of);

	// When, in the reader's order and clock, in `zone` (UTC when null): "Nov
	// 19, 12:20 pm" / "19 Nov, 12:20", with the year when it is not
	// `this_year`. display::short_date_time for a stored Wt time; "" when it
	// is not valid.
	std::string activity_time(const Wt::WDateTime& at, const display::date_format& formats,
	                          const std::chrono::time_zone* zone, std::chrono::year this_year);

	// The year it is now in `zone` (UTC when null): activity_time's this_year.
	// display's, so there is one rule (display/date_format.hpp).
	using display::current_year;
} // namespace tasks
