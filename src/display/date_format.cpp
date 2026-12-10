#include "display/date_format.hpp"

#include <array>
#include <format>

#include "text.hpp"

namespace display
{
	namespace
	{
		using namespace std::string_view_literals;

		constexpr std::array month_first_tags{"en-us"sv, "en"sv,    "en-ph"sv, "en-as"sv, "en-gu"sv,
		                                      "en-mp"sv, "en-pr"sv, "en-um"sv, "en-vi"sv, "es-us"sv};
		// Bare language tags cover their regions (zh covers zh-TW); the regional
		// ones are the exceptions to a day-first language.
		constexpr std::array year_first_tags{"zh"sv, "ja"sv,    "ko"sv,    "hu"sv, "lt"sv, "mn"sv,
		                                     "sv"sv, "en-ca"sv, "fr-ca"sv, "eu"sv, "fa"sv};

		bool in(const auto& table, std::string_view tag)
		{
			for(auto t: table)
				if(t == tag)
					return true;
			return false;
		}

		std::string_view language_of(std::string_view tag)
		{
			return tag.substr(0, tag.find('-'));
		}


		std::string weekday_name(std::chrono::year_month_day d)
		{
			return std::format("{:%A}", std::chrono::sys_days{d});
		}

		std::string day_number(std::chrono::year_month_day d)
		{
			return std::to_string(static_cast<unsigned>(d.day()));
		}

		std::string year_number(std::chrono::year_month_day d)
		{
			return std::to_string(static_cast<int>(d.year()));
		}
	}

	std::string_view to_slug(order_setting s)
	{
		switch(s)
		{
		case order_setting::month_first:
			return "month";
		case order_setting::day_first:
			return "day";
		case order_setting::year_first:
			return "year";
		case order_setting::browser:
			break;
		}
		return "browser";
	}

	order_setting order_setting_from(std::string_view slug)
	{
		if(slug == "month")
			return order_setting::month_first;
		if(slug == "day")
			return order_setting::day_first;
		if(slug == "year")
			return order_setting::year_first;
		return order_setting::browser;
	}

	date_order date_order_for(std::string_view accept_language)
	{
		if(text::is_blank(accept_language))
			return date_order::month_first;

		// First tag only, parameters (";q=...") dropped.
		auto first            = accept_language.substr(0, accept_language.find(','));
		first                 = text::trim(first.substr(0, first.find(';')));
		const std::string tag = text::to_lower(first);

		if(in(month_first_tags, tag))
			return date_order::month_first;
		if(in(year_first_tags, tag) || in(year_first_tags, language_of(tag)))
			return date_order::year_first;
		return date_order::day_first;
	}

	date_format resolve(order_setting setting, bool clock_24h, std::string_view accept_language)
	{
		date_format f;
		f.clock_24h = clock_24h;
		switch(setting)
		{
		case order_setting::month_first:
			f.order = date_order::month_first;
			break;
		case order_setting::day_first:
			f.order = date_order::day_first;
			break;
		case order_setting::year_first:
			f.order = date_order::year_first;
			break;
		case order_setting::browser:
			f.order = date_order_for(accept_language);
			break;
		}
		return f;
	}

	std::string weekday_name(std::chrono::weekday day)
	{
		return std::format("{:%A}", day);
	}

	std::string short_weekday_name(std::chrono::weekday day)
	{
		return std::format("{:%a}", day);
	}

	std::string month_name(std::chrono::month m)
	{
		return std::format("{:%B}", m);
	}

	std::string short_month_name(std::chrono::month m)
	{
		return std::format("{:%b}", m);
	}

	std::string plain_date(std::chrono::year_month_day d, const date_format& f)
	{
		switch(f.order)
		{
		case date_order::day_first:
			return day_number(d) + " " + month_name(d.month()) + " " + year_number(d);
		case date_order::year_first:
			return year_number(d) + " " + month_name(d.month()) + " " + day_number(d);
		case date_order::month_first:
			break;
		}
		return month_name(d.month()) + " " + day_number(d) + ", " + year_number(d);
	}

	std::string date_range(std::chrono::year_month_day first, std::chrono::year_month_day last, const date_format& f)
	{
		if(first == last)
			return plain_date(first, f);
		if(first.year() != last.year())
			return plain_date(first, f) + " to " + plain_date(last, f);
		// The year once: at the end, or (year first) at the start.
		switch(f.order)
		{
		case date_order::day_first:
			return day_number(first) + " " + month_name(first.month()) + " to " + plain_date(last, f);
		case date_order::year_first:
			return plain_date(first, f) + " to " + month_name(last.month()) + " " + day_number(last);
		case date_order::month_first:
			break;
		}
		return month_name(first.month()) + " " + day_number(first) + " to " + plain_date(last, f);
	}

	std::string long_date(std::chrono::year_month_day d, const date_format& f)
	{
		const std::string sep = f.order == date_order::day_first ? " " : ", ";
		return weekday_name(d) + sep + plain_date(d, f);
	}

	std::string bell_date(std::chrono::year_month_day d, const date_format& f)
	{
		if(f.order == date_order::day_first)
			return weekday_name(d) + " " + day_number(d) + " " + month_name(d.month());
		return weekday_name(d) + ", " + month_name(d.month()) + " " + day_number(d);
	}

	std::string short_date(std::chrono::year_month_day d, const date_format& f, bool with_year)
	{
		const auto month = short_month_name(d.month());
		switch(f.order)
		{
		case date_order::day_first:
			return day_number(d) + " " + month + (with_year ? " " + year_number(d) : std::string{});
		case date_order::year_first:
			return (with_year ? year_number(d) + " " : std::string{}) + month + " " + day_number(d);
		case date_order::month_first:
			break;
		}
		return month + " " + day_number(d) + (with_year ? ", " + year_number(d) : std::string{});
	}

	std::string clock(std::chrono::seconds since_midnight, const date_format& f)
	{
		const auto minutes = std::chrono::duration_cast<std::chrono::minutes>(since_midnight).count();
		const int  h       = static_cast<int>(minutes / 60 % 24);
		const int  m       = static_cast<int>(minutes % 60);
		if(f.clock_24h)
			return std::format("{:02}:{:02}", h, m);
		const int h12 = h % 12 == 0 ? 12 : h % 12;
		return std::format("{}:{:02} {}", h12, m, h < 12 ? "am" : "pm");
	}

	std::string date_time(std::chrono::year_month_day d, std::chrono::seconds since_midnight, const date_format& f)
	{
		return plain_date(d, f) + ", " + clock(since_midnight, f);
	}

	namespace
	{
		std::chrono::local_seconds in_zone(std::chrono::sys_seconds t, const std::chrono::time_zone* zone)
		{
			return zone != nullptr ? zone->to_local(t) : std::chrono::local_seconds{t.time_since_epoch()};
		}
	} // namespace

	std::string short_date_time(std::chrono::sys_seconds at, const date_format& f,
	                            const std::chrono::time_zone* zone, std::chrono::year this_year)
	{
		const auto                        local_time = in_zone(at, zone);
		const auto                        day_start  = std::chrono::floor<std::chrono::days>(local_time);
		const std::chrono::year_month_day day{day_start};
		const auto since_midnight = std::chrono::duration_cast<std::chrono::seconds>(local_time - day_start);
		return short_date(day, f, day.year() != this_year) + ", " + clock(since_midnight, f);
	}

	std::string date_time(std::chrono::sys_seconds at, const date_format& f, const std::chrono::time_zone* zone)
	{
		const auto local_time = in_zone(at, zone);
		const auto day_start  = std::chrono::floor<std::chrono::days>(local_time);
		return date_time(std::chrono::year_month_day{day_start},
		                 std::chrono::duration_cast<std::chrono::seconds>(local_time - day_start), f);
	}

	namespace
	{
		// "Sat, Mar 14" / "Sat 14 Mar", and "Sat, Jan 9, 2027" outside this_year.
		std::string event_day(std::chrono::year_month_day d, const date_format& f, std::chrono::year this_year)
		{
			const auto        weekday = short_weekday_name(std::chrono::weekday{std::chrono::sys_days{d}});
			const std::string sep     = f.order == date_order::day_first ? " " : ", ";
			return weekday + sep + short_date(d, f, d.year() != this_year);
		}
	} // namespace

	std::string event_when(const event_span& span, const date_format& f, std::chrono::year this_year)
	{
		const auto first = event_day(span.start_day, f, this_year);
		if(span.end_day.has_value() && *span.end_day != span.start_day)
		{
			const auto at = [&f](std::string day, const std::optional<std::chrono::seconds>& time) {
				return time.has_value() ? day + ", " + clock(*time, f) : day;
			};
			return at(first, span.start_time) + " – " + at(event_day(*span.end_day, f, this_year), span.end_time);
		}
		if(!span.start_time.has_value())
		{
			return first;
		}
		if(span.end_time.has_value())
		{
			return first + " · " + clock(*span.start_time, f) + " – " + clock(*span.end_time, f);
		}
		return first + " · from " + clock(*span.start_time, f);
	}

	std::chrono::year current_year(const std::chrono::time_zone* zone)
	{
		const auto now = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
		return std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(in_zone(now, zone))}.year();
	}
}
