#include "activity_feed.hpp"

#include <Wt/WDate.h>

#include <algorithm>
#include <charconv>
#include <optional>
#include <ranges>

#include "tasks/tasks_routes.hpp"
#include "text.hpp"
#include "widgets/date_text.hpp"

namespace tasks
{
	namespace
	{
		// The tie-break within one instant: what was done, then what was
		// said about it, then what was attached to it. An archive with a
		// reason writes its event and its comment in one transaction.
		int rank(enum activity_item::kind k)
		{
			switch(k)
			{
			case activity_item::event:
				return 0;
			case activity_item::comment:
				return 1;
			case activity_item::attachment:
				return 2;
			}
			return 3;
		}

		constexpr std::string_view open_quote  = "\xE2\x80\x9C"; // “
		constexpr std::string_view close_quote = "\xE2\x80\x9D"; // ”

		std::string quoted(const std::string& text)
		{
			return std::string{open_quote} + text + std::string{close_quote};
		}

		// No exceptions: field_change values are free text to the schema, and
		// a row this code did not write must not take the page down.
		std::optional<long long> parse_id(std::string_view text)
		{
			long long  value  = 0;
			const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
			if(text.empty() || result.ec != std::errc{} || result.ptr != text.data() + text.size())
			{
				return std::nullopt;
			}
			return value;
		}

		// "3,5" -> {3, 5}, the way update_task stores an assignee set.
		std::vector<long long> parse_ids_csv(std::string_view text)
		{
			std::vector<long long> ids;
			for(const auto piece: text | std::views::split(','))
			{
				if(const auto id = parse_id(std::string_view{piece.begin(), piece.end()}); id.has_value())
				{
					ids.push_back(*id);
				}
			}
			return ids;
		}

		// Clauses of one edit: "a", "a, and b", "a, b, and c" — the comma
		// before the last because a clause may hold an "and" of its own.
		std::string clause_list(const std::vector<std::string>& clauses)
		{
			std::string out;
			for(std::size_t i = 0; i < clauses.size(); ++i)
			{
				if(i > 0)
				{
					out += i + 1 == clauses.size() ? ", and " : ", ";
				}
				out += clauses[i];
			}
			return out;
		}

		std::optional<std::chrono::year_month_day> stored_day(const std::string& text)
		{
			const auto d = Wt::WDate::fromString(Wt::WString::fromUTF8(text), "yyyy-MM-dd");
			if(!d.isValid())
			{
				return std::nullopt;
			}
			return ui::calendar_day(d);
		}

		std::string day_words(const std::string& stored, const display::date_format& f, std::chrono::year event_year)
		{
			const auto d = stored_day(stored);
			// Shown as stored rather than invented, as an unparsable type id is.
			return d ? display::short_date(*d, f, d->year() != event_year) : stored;
		}

		std::string type_words(const std::string& stored, const type_name_fn& type_name)
		{
			const auto id = parse_id(stored);
			if(!id)
			{
				return stored;
			}
			return type_name ? type_name(*id) : "type " + stored;
		}

		std::string names(const std::vector<long long>& ids, const name_fn& name_of)
		{
			std::vector<std::string> out;
			for(const auto id: ids)
			{
				out.push_back(name_of(id));
			}
			return text::join_and(out);
		}

		std::string status_words(const std::string& stored)
		{
			const auto s = status_from_string(stored);
			return s ? std::string{status_label(*s)} : stored;
		}

		std::string date_clause(std::string_view which, const field_change_entry& c, const display::date_format& f,
		                        std::chrono::year event_year)
		{
			const std::string field{which};
			if(c.old_value.empty())
			{
				return "set the " + field + " to " + day_words(c.new_value, f, event_year);
			}
			if(c.new_value.empty())
			{
				return "removed the " + field;
			}
			return "changed the " + field + " from " + day_words(c.old_value, f, event_year) + " to " +
			       day_words(c.new_value, f, event_year);
		}

		std::string change_clause(const field_change_entry& c, const name_fn& name_of, const display::date_format& f,
		                          const type_name_fn& type_name, std::chrono::year event_year)
		{
			if(c.field_name == "title")
			{
				return "renamed this from " + quoted(c.old_value) + " to " + quoted(c.new_value);
			}
			if(c.field_name == "description")
			{
				return "edited the description";
			}
			if(c.field_name == "type_id")
			{
				const auto old_id = parse_id(c.old_value);
				const auto new_id = parse_id(c.new_value);
				if(old_id == 0)
				{
					return "set the type to " + type_words(c.new_value, type_name);
				}
				if(new_id == 0)
				{
					return "removed the type " + type_words(c.old_value, type_name);
				}
				return "changed the type from " + type_words(c.old_value, type_name) + " to " +
				       type_words(c.new_value, type_name);
			}
			if(c.field_name == "start_date")
			{
				return date_clause("start date", c, f, event_year);
			}
			if(c.field_name == "end_date")
			{
				return date_clause("end date", c, f, event_year);
			}
			if(c.field_name == "assignees")
			{
				const auto             before = parse_ids_csv(c.old_value);
				const auto             after  = parse_ids_csv(c.new_value);
				std::vector<long long> added;
				std::vector<long long> removed;
				for(const auto id: after)
				{
					if(!std::ranges::contains(before, id))
					{
						added.push_back(id);
					}
				}
				for(const auto id: before)
				{
					if(!std::ranges::contains(after, id))
					{
						removed.push_back(id);
					}
				}
				std::vector<std::string> parts;
				if(!added.empty())
				{
					parts.push_back("assigned " + names(added, name_of));
				}
				if(!removed.empty())
				{
					parts.push_back("unassigned " + names(removed, name_of));
				}
				return parts.empty() ? std::string{"changed the assignees"} : clause_list(parts);
			}
			if(c.field_name == "status")
			{
				return "moved this to " + status_words(c.new_value);
			}
			return "changed " + c.field_name;
		}

		const field_change_entry* change_named(const task_event_entry& e, std::string_view field)
		{
			const auto found = std::ranges::find(e.changes, field, &field_change_entry::field_name);
			return found == e.changes.end() ? nullptr : &*found;
		}

		// The blocker's title: new_value when it was gained, old_value when lost.
		std::string blocker_title(const task_event_entry& e)
		{
			const auto* const c = change_named(e, "blocker");
			if(c == nullptr)
			{
				return "a task";
			}
			return c->new_value.empty() ? c->old_value : c->new_value;
		}

		std::chrono::sys_seconds instant(const Wt::WDateTime& at)
		{
			return std::chrono::sys_seconds{std::chrono::seconds{at.toTime_t()}};
		}
	} // namespace

	std::vector<activity_item> build_activity(const std::vector<task_event_entry>& events,
	                                          const std::vector<comment_entry>&    comments,
	                                          const std::vector<attachment_entry>& attachments)
	{
		std::vector<activity_item> items;
		items.reserve(events.size() + comments.size() + attachments.size());
		for(std::size_t i = 0; i < events.size(); ++i)
		{
			items.push_back({activity_item::event, events[i].occurred_at, events[i].actor_id, i});
		}
		for(std::size_t i = 0; i < comments.size(); ++i)
		{
			items.push_back({activity_item::comment, comments[i].created_at, comments[i].author_id, i});
		}
		for(std::size_t i = 0; i < attachments.size(); ++i)
		{
			items.push_back({activity_item::attachment, attachments[i].created_at, attachments[i].uploader_id, i});
		}
		// Stable: within one instant and one kind, the order each list came in.
		std::ranges::stable_sort(items, [](const activity_item& a, const activity_item& b) {
			if(a.at != b.at)
			{
				return a.at < b.at;
			}
			return rank(a.kind) < rank(b.kind);
		});
		return items;
	}

	long long copied_from_of(const task_event_entry& event)
	{
		if(event.event_type != "copied")
		{
			return 0;
		}
		const auto* const c = change_named(event, "copied_from");
		return c == nullptr ? 0 : detail::positive_id(c->new_value);
	}

	std::string describe_event(const task_event_entry& e, const name_fn& name_of,
	                           const display::date_format& formats, const type_name_fn& type_name)
	{
		const auto& type = e.event_type;
		if(type == "created")
			return "created this task";
		if(type == "copied")
		{
			const auto from = copied_from_of(e);
			return from != 0 ? "copied this from #" + std::to_string(from)
			                 : std::string{"copied this from another task"};
		}
		if(type == "archived")
			return "archived this task";
		if(type == "unarchived")
			return "restored this task from the archive";
		if(type == "assignee_purged")
			return "removed a departed member from the assignees";
		if(type == "blocker_added")
			return "added blocker " + blocker_title(e);
		if(type == "blocker_removed")
			return "removed blocker " + blocker_title(e);
		if(type == "blocked")
			return "blocked this: " + blocker_title(e) + " is not finished";
		if(type == "unblocked")
			return "unblocked this: " + blocker_title(e) + " no longer blocks it";
		if(type == "moved")
		{
			const auto* const c = change_named(e, "status");
			return c != nullptr ? "moved this to " + status_words(c->new_value)
			                    : std::string{"reordered this in its column"};
		}
		if(type == "checklist_added" || type == "checklist_renamed" || type == "checklist_deleted")
		{
			const auto* const c = change_named(e, "checklist");
			if(c == nullptr)
			{
				return type == "checklist_added"     ? "added a checklist"
				       : type == "checklist_renamed" ? "renamed a checklist"
				                                     : "deleted a checklist";
			}
			if(type == "checklist_added")
				return "added the checklist " + c->new_value;
			if(type == "checklist_renamed")
				return "renamed the checklist " + c->old_value + " to " + c->new_value;
			std::string       out   = "deleted the checklist " + c->old_value;
			const auto* const items = change_named(e, "items");
			if(items != nullptr && items->old_value != "0" && !items->old_value.empty())
			{
				out += " (" + items->old_value + (items->old_value == "1" ? " item)" : " items)");
			}
			return out;
		}
		if(type == "attachment_removed")
		{
			const auto* const file   = change_named(e, "attachment");
			const auto* const reason = change_named(e, "reason");
			std::string out = "removed the attachment " + (file != nullptr ? file->old_value : std::string{"a file"});
			if(reason != nullptr && !reason->new_value.empty())
			{
				out += ", giving the reason " + quoted(reason->new_value);
			}
			return out;
		}
		if(type == "edited")
		{
			if(e.changes.empty())
			{
				return "edited this task";
			}
			const auto year =
			  std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(instant(e.occurred_at))}.year();
			std::vector<std::string> clauses;
			for(const auto& c: e.changes)
			{
				clauses.push_back(change_clause(c, name_of, formats, type_name, year));
			}
			return clause_list(clauses);
		}
		return type;
	}

	std::string activity_actor(long long actor_id, const name_fn& name_of)
	{
		return actor_id == 0 ? std::string{"The site"} : name_of(actor_id);
	}

	std::string activity_time(const Wt::WDateTime& at, const display::date_format& formats,
	                          const std::chrono::time_zone* zone, std::chrono::year this_year)
	{
		return at.isValid() ? display::short_date_time(instant(at), formats, zone, this_year) : std::string{};
	}
} // namespace tasks
