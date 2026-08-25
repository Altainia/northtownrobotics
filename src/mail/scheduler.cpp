#include "mail/scheduler.hpp"

#include <chrono>

namespace mail
{
	bool is_due(const Wt::WDateTime&                now_local,
	            int                                 minutes_from_midnight,
	            const std::optional<Wt::WDateTime>& watermark)
	{
		const auto today_at = Wt::WDateTime{now_local.date(),
		                                    Wt::WTime{minutes_from_midnight / 60, minutes_from_midnight % 60}};

		// Not yet their time today.
		if(now_local < today_at)
		{
			return false;
		}

		// Never sent: due as soon as their time passes. nullopt is not the
		// epoch — a new recipient is owed their next digest, not every message
		// the site has ever recorded.
		if(!watermark.has_value())
		{
			return true;
		}

		// Sent at or after today's scheduled instant already. This is what
		// stops a 15-minute tick sending four digests in an hour.
		return *watermark < today_at;
	}

	Wt::WDateTime to_local(const Wt::WDateTime& utc, const std::string& iana_zone)
	{
		try
		{
			const std::chrono::zoned_time zoned{iana_zone, utc.toTimePoint()};
			const auto                    local = zoned.get_local_time();
			const auto days  = std::chrono::floor<std::chrono::days>(local);
			const std::chrono::year_month_day ymd{days};
			const std::chrono::hh_mm_ss       hms{local - days};

			return Wt::WDateTime{
			  Wt::WDate{static_cast<int>(ymd.year()), static_cast<int>(static_cast<unsigned>(ymd.month())),
			            static_cast<int>(static_cast<unsigned>(ymd.day()))},
			  Wt::WTime{static_cast<int>(hms.hours().count()), static_cast<int>(hms.minutes().count()),
			            static_cast<int>(hms.seconds().count())}};
		}
		catch(const std::exception&)
		{
			// An unknown zone name, or a build with no tzdata. Returning the
			// UTC instant unchanged is wrong by some hours, which is visible
			// and complainable; throwing here would take the sending loop
			// down over a configuration typo.
			return utc;
		}
	}

	Wt::WDateTime local_now(const std::string& iana_zone) { return to_local(Wt::WDateTime::currentDateTime(), iana_zone); }
} // namespace mail
