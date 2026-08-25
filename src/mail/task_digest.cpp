#include "mail/task_digest.hpp"

#include <string>

#include "mail/scheduler.hpp"

namespace mail
{
	std::optional<message> compose_task_digest(const std::vector<digest_item>& items,
	                                            const std::string&              to,
	                                            const std::string&              site_url,
	                                            const std::string&              display_zone)
	{
		if(items.empty())
		{
			return std::nullopt;
		}

		const auto count = items.size();

		message m;
		m.to      = to;
		m.kind    = message_kind::digest;
		m.subject = "Northtown Robotics: " + std::to_string(count) + (count == 1 ? " update" : " updates")
		          + " on tasks you watch";

		std::string body = "Activity on tasks you watch that you have not read yet.\n\n";

		const auto listed = count < digest_entry_cap ? count : digest_entry_cap;
		for(std::size_t i = 0; i < listed; ++i)
		{
			const auto& d     = items[i];
			const auto  local = to_local(d.occurred_at, display_zone);
			body += local.time().toString("HH:mm").toUTF8() + "  " + d.actor_name + " " + d.kind + " on \""
			      + d.task_title + "\"\n" + "    " + site_url + "/tasks/" + std::to_string(d.task_id) + "\n\n";
		}

		if(count > digest_entry_cap)
		{
			body += "and " + std::to_string(count - digest_entry_cap) + " more.\n\n";
		}

		body += "All of it: " + site_url + "/tasks\n"
		      + "Change when this arrives, or stop it, on " + site_url + "/members\n";

		m.body = body;
		return m;
	}
} // namespace mail
