#include "mail/task_digest.hpp"

#include <format>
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

		const auto listed = count < digest_entry_cap ? count : digest_entry_cap;
		for(std::size_t i = 0; i < listed; ++i)
		{
			const auto& d     = items[i];
			const auto  local = to_local(d.occurred_at, display_zone);
			std::format_to(std::back_inserter(body),
			               "{}  {} {} on \"{}\"\n    {}/tasks/{}\n\n",
			               display::clock(std::chrono::seconds{local.time().hour() * 3600 + local.time().minute() * 60}, formats),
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
