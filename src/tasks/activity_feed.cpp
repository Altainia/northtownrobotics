#include "activity_feed.hpp"

#include <Wt/WDate.h>

#include <algorithm>
#include <charconv>
#include <optional>
#include <ranges>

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
			case activity_item::event: return 0;
			case activity_item::comment: return 1;
			case activity_item::attachment: return 2;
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

		// "a", "a and b", "a, b and c".
		std::string and_list(const std::vector<std::string>& parts)
		{
			std::string out;
			for(std::size_t i = 0; i < parts.size(); ++i)
			{
				if(i > 0)
				{
					out += i + 1 == parts.size() ? " and " : ", ";
				}
				out += parts[i];
			}
			return out;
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
			return std::chrono::year_month_day{std::chrono::year{d.year()},
			                                   std::chrono::month{static_cast<unsigned>(d.month())},
			                                   std::chrono::day{static_cast<unsigned>(d.day())}};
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
			return and_list(out);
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
				const auto before = parse_ids_csv(c.old_value);
				const auto after  = parse_ids_csv(c.new_value);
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

		std::chrono::local_seconds local(std::chrono::sys_seconds t, const std::chrono::time_zone* zone)
		{
			return zone != nullptr ? zone->to_local(t) : std::chrono::local_seconds{t.time_since_epoch()};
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

	std::string describe_event(const task_event_entry& e, const name_fn& name_of, const display::date_format& formats,
	                           const type_name_fn& type_name)
	{
		const auto& type = e.event_type;
		if(type == "created") return "created this task";
		if(type == "archived") return "archived this task";
		if(type == "unarchived") return "restored this task from the archive";
		if(type == "assignee_purged") return "removed a departed member from the assignees";
		if(type == "blocker_added") return "added blocker " + blocker_title(e);
		if(type == "blocker_removed") return "removed blocker " + blocker_title(e);
		if(type == "blocked") return "blocked this: " + blocker_title(e) + " is not finished";
		if(type == "unblocked") return "unblocked this: " + blocker_title(e) + " no longer blocks it";
		if(type == "moved")
		{
			const auto* const c = change_named(e, "status");
			return c != nullptr ? "moved this to " + status_words(c->new_value)
			                    : std::string{"reordered this in its column"};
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
			const auto year = std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(instant(e.occurred_at))}.year();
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
		if(!at.isValid())
		{
			return {};
		}
		const auto local_time = local(instant(at), zone);
		const auto day_start  = std::chrono::floor<std::chrono::days>(local_time);
		const std::chrono::year_month_day day{day_start};
		const auto since_midnight = std::chrono::duration_cast<std::chrono::seconds>(local_time - day_start);
		return display::short_date(day, formats, day.year() != this_year) + ", " +
		       display::clock(since_midnight, formats);
	}

	std::chrono::year current_year(const std::chrono::time_zone* zone)
	{
		const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		return std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(local(now, zone))}.year();
	}
} // namespace tasks
