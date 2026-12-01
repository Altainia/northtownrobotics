#include "mail/task_digest.hpp"

#include <chrono>
#include <format>
#include <stdexcept>
#include <iterator>
#include <string>
#include <utility>

#include "mail/scheduler.hpp"

namespace mail
{
	std::optional<message> compose_task_digest(const std::vector<digest_item>& items,
	                                            const std::string&              to,
	                                            const std::string&              site_url,
	                                            const std::string&              display_zone,
	                                            const display::date_format&     formats)
	{
		if(items.empty())
		{
			return std::nullopt;
		}

		const auto count = items.size();

		message m;
		m.to      = to;
		m.kind    = message_kind::digest;
		m.subject = std::format("Northtown Robotics: {} update{} on tasks you watch",
		                        count,
		                        count == 1 ? "" : "s");

		std::string body = "Activity on tasks you watch that you have not read yet.\n\n";

		// The date as well as the time: an item stays in every digest until
		// it is read, so one can be days or weeks old. Shown in the zone the
		// digest is for, with the year only when it is not this year.
		const std::chrono::time_zone* zone = nullptr;
		try
		{
			zone = std::chrono::locate_zone(display_zone);
		}
		catch(const std::runtime_error&)
		{
			// An unknown zone name prints UTC, as to_local does.
		}
		const auto this_year = display::current_year(zone);

		const auto listed = count < digest_entry_cap ? count : digest_entry_cap;
		for(std::size_t i = 0; i < listed; ++i)
		{
			const auto& d = items[i];
			const auto  at =
			  std::chrono::sys_seconds{std::chrono::seconds{static_cast<long long>(d.occurred_at.toTime_t())}};
			std::format_to(std::back_inserter(body),
			               "{}  {} {} on \"{}\"\n    {}/tasks/{}\n\n",
			               display::short_date_time(at, formats, zone, this_year),
			               d.actor_name,
			               d.kind,
			               d.task_title,
			               site_url,
			               d.task_id);
		}

		if(count > digest_entry_cap)
		{
			std::format_to(std::back_inserter(body), "and {} more.\n\n", count - digest_entry_cap);
		}

		std::format_to(std::back_inserter(body),
		               "All of it: {0}/tasks\nChange when this arrives, or stop it, on {0}/members\n",
		               site_url);

		m.body = std::move(body);
		return m;
	}
} // namespace mail
