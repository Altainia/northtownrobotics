#include "mail/contact_digest.hpp"

#include <chrono>
#include <format>
#include <iterator>
#include <utility>

#include "mail/scheduler.hpp"

namespace mail
{
	namespace
	{
		// A wall time to_local already put in the display zone, as the
		// reader's short date and clock: display::short_date_time with no
		// zone of its own, so to_local's fallback for an unknown zone name
		// (UTC, unchanged) is the only conversion there is.
		std::string local_short_date_time(const Wt::WDateTime& local, std::chrono::year this_year,
		                                  const display::date_format& formats)
		{
			return display::short_date_time(std::chrono::sys_seconds{std::chrono::seconds{local.toTime_t()}}, formats,
			                                nullptr, this_year);
		}
	}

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
	                                              const std::string&                          display_zone,
	                                              const display::date_format&                 formats)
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
		const auto this_year = std::chrono::year{to_local(Wt::WDateTime::currentDateTime(), display_zone).date().year()};
		for(const auto& submission: since)
		{
			// The name and when it arrived, in the site's zone rather than
			// UTC — see this function's header. Deliberately not the subject
			// line, the address, or a word of the body.
			std::format_to(std::back_inserter(body),
			               "  - {}, {}\n",
			               submission.name,
			               local_short_date_time(to_local(submission.received_at, display_zone), this_year, formats));
		}
		std::format_to(std::back_inserter(body), "\nRead them at {}/admin/inbox\n", site_url);

		m.body = std::move(body);
		return m;
	}
} // namespace mail
