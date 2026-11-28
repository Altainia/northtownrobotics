#include "widgets/date_text.hpp"

namespace ui
{
	namespace
	{
		std::chrono::sys_seconds instant(const Wt::WDateTime& at_utc)
		{
			return std::chrono::sys_seconds{std::chrono::seconds{at_utc.toTime_t()}};
		}
	}

	std::string short_when(const Wt::WDateTime& at_utc, const display::date_format& f,
	                       const std::chrono::time_zone* zone)
	{
		if(!at_utc.isValid())
		{
			return {};
		}
		return display::short_date_time(instant(at_utc), f, zone, display::current_year(zone));
	}

	std::string full_when(const Wt::WDateTime& at_utc, const display::date_format& f,
	                      const std::chrono::time_zone* zone)
	{
		if(!at_utc.isValid())
		{
			return {};
		}
		return display::date_time(instant(at_utc), f, zone);
	}
}
