#include "mail/contact_digest.hpp"

#include <format>
#include <iterator>
#include <utility>

#include "mail/scheduler.hpp"

namespace mail
{
	std::vector<contact_submission_entry> submissions_since(const std::vector<contact_submission_entry>& all,
	                                                        const std::optional<Wt::WDateTime>& watermark)
	{
		std::vector<contact_submission_entry> out;
		for(const auto& submission: all)
		{
			// Strictly after. A submission AT the watermark was in the last
			// digest, and including it again would make every digest overlap
			// the one before it.
			if(!watermark.has_value() || submission.received_at > *watermark)
			{
				out.push_back(submission);
			}
		}
		return out;
	}

	std::optional<message> compose_contact_digest(const std::vector<contact_submission_entry>& since,
	                                              const std::string&                          to,
	                                              const std::string&                          site_url,
	                                              const std::string&                          display_zone)
	{
		if(since.empty())
		{
			return std::nullopt;
		}

		message m;
		m.to   = to;
		m.kind = message_kind::digest;

		const auto count = since.size();
		m.subject = std::format("{} new contact submission{}", count, count == 1 ? "" : "s");

		auto body = std::format("The contact form received {} new message{}.\n\n", count, count == 1 ? "" : "s");
		for(const auto& submission: since)
		{
			// The name and when it arrived, in the site's zone rather than
			// UTC — see this function's header. Deliberately not the subject
			// line, the address, or a word of the body.
			std::format_to(std::back_inserter(body),
			               "  - {}, {}\n",
			               submission.name,
			               to_local(submission.received_at, display_zone).toString("yyyy-MM-dd HH:mm").toUTF8());
		}
		std::format_to(std::back_inserter(body), "\nRead them at {}/admin/inbox\n", site_url);

		m.body = std::move(body);
		return m;
	}
} // namespace mail
