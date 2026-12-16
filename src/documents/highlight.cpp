#include "documents/highlight.hpp"

#include <algorithm>
#include <tuple>

#include "attendance/team_clock.hpp"

namespace documents
{
	using std::chrono::sys_seconds;
	using std::chrono::year_month_day;

	year_month_day today_in(sys_seconds now, const std::chrono::time_zone* zone)
	{
		if(zone == nullptr)
		{
			return year_month_day{std::chrono::floor<std::chrono::days>(now)};
		}
		return attendance::local_day(now, zone);
	}

	documents_link documents_link_for(std::size_t counted)
	{
		if(counted == 0)
		{
			return {.style_class = {}, .name = "Documents"};
		}
		return {.style_class = "member-link-highlighted",
		        .name        = "Documents, " + std::to_string(counted) + " highlighted"};
	}

	namespace
	{
		constexpr int most_days  = 365;
		constexpr int most_weeks = 52;

		// The day's next local midnight: day_bounds' end, or UTC's.
		sys_seconds end_of(year_month_day day, const std::chrono::time_zone* zone)
		{
			if(zone == nullptr)
			{
				return sys_seconds{std::chrono::sys_days{day} + std::chrono::days{1}};
			}
			return attendance::day_bounds(day, zone).second;
		}
	} // namespace

	std::string_view highlight_refusal_sentence(highlight_refusal r, span_unit unit)
	{
		switch(r)
		{
		case highlight_refusal::bad_count:
			return unit == span_unit::weeks ? "Enter a whole number from 1 to 52."
			                                : "Enter a whole number from 1 to 365.";
		case highlight_refusal::bad_date:
			return "Enter a date.";
		case highlight_refusal::past_date:
			return "Choose today or a later date.";
		case highlight_refusal::far_date:
			return "Choose a date within a year.";
		case highlight_refusal::unknown_choice:
			return "Choose how long to highlight it.";
		}
		return "";
	}

	std::chrono::year_month_day last_day_of(sys_seconds until, const std::chrono::time_zone* zone)
	{
		// One second before the end is still inside the last day, whatever
		// its length.
		return today_in(until - std::chrono::seconds{1}, zone);
	}

	std::expected<std::optional<sys_seconds>, highlight_refusal> highlight_end(const highlight_choice&       c,
	                                                                           sys_seconds                   now,
	                                                                           const std::chrono::time_zone* zone)
	{
		const auto today = today_in(now, zone);
		switch(c.how)
		{
		case highlight_choice::kind::indefinitely:
			return std::optional<sys_seconds>{};
		case highlight_choice::kind::for_span:
		{
			const int most = c.unit == span_unit::weeks ? most_weeks : most_days;
			if(c.count < 1 || c.count > most)
			{
				return std::unexpected{highlight_refusal::bad_count};
			}
			const int  days = c.unit == span_unit::weeks ? c.count * 7 : c.count;
			const auto last = year_month_day{std::chrono::sys_days{today} + std::chrono::days{days}};
			return std::optional{end_of(last, zone)};
		}
		case highlight_choice::kind::until:
		{
			const auto day = attendance::parse_iso_day(c.until_date);
			if(!day)
			{
				return std::unexpected{highlight_refusal::bad_date};
			}
			if(std::chrono::sys_days{*day} < std::chrono::sys_days{today})
			{
				return std::unexpected{highlight_refusal::past_date};
			}
			if(std::chrono::sys_days{*day} > std::chrono::sys_days{today} + std::chrono::days{most_days})
			{
				return std::unexpected{highlight_refusal::far_date};
			}
			return std::optional{end_of(*day, zone)};
		}
		}
		return std::unexpected{highlight_refusal::unknown_choice};
	}

	highlight_view highlights_for(const auth::session_data& viewer, const std::vector<document_entry>& docs,
	                              const std::vector<highlight_role_entry>& roles,
	                              const std::optional<Wt::WDateTime>& seen_at, const Wt::WDateTime& now)
	{
		highlight_view view;
		if(!viewer.logged_in)
		{
			return view;
		}
		const auto own = role_bit(viewer.user_role);
		for(const auto& d: docs)
		{
			if(!highlighted_now(d, now))
			{
				continue;
			}
			if(may_open(viewer, d.roles))
			{
				view.listed.push_back(d);
			}
			if((d.roles & own) == 0)
			{
				continue;
			}
			++view.counted;
			const bool reached_unseen = std::ranges::any_of(roles, [&](const highlight_role_entry& r) {
				return r.document_id == d.id && r.role == viewer.user_role && r.by_user_id != viewer.user_id &&
				       (!seen_at.has_value() || *seen_at < r.since);
			});
			if(reached_unseen)
			{
				view.unseen.insert(d.id);
			}
		}
		std::ranges::sort(view.listed, [](const document_entry& a, const document_entry& b) {
			// Most recent first, then by title (then id, for a stable order).
			return std::tuple{b.highlighted_at, a.title, a.id} < std::tuple{a.highlighted_at, b.title, b.id};
		});
		return view;
	}
} // namespace documents
