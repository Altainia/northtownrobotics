#include "attendance/visits.hpp"

#include <algorithm>
#include <set>
#include <tuple>

namespace attendance
{
	namespace
	{
		// The entries that count on `day`, in order: on that day, not voided,
		// and not a double press.
		std::vector<entry_view> counting(year_month_day day, std::vector<entry_view> entries, const time_zone* zone)
		{
			const auto [start, end] = day_bounds(day, zone);
			std::erase_if(entries,
			              [start, end](const entry_view& e) { return e.voided || e.at < start || e.at >= end; });
			// By time, then by id, so two entries at the same second always
			// pair the same way.
			std::ranges::sort(entries, {}, [](const entry_view& e) { return std::tuple{e.at, e.id}; });

			std::vector<entry_view>    kept;
			std::optional<sys_seconds> previous_terminal;
			for(const auto& e: entries)
			{
				if(e.terminal)
				{
					// Measured from the last terminal entry that counted.
					// Voided entries are already gone, corrections never set
					// it, and a dropped press does not either.
					if(previous_terminal.has_value() && e.at - *previous_terminal <= double_press_window)
					{
						continue;
					}
					previous_terminal = e.at;
				}
				kept.push_back(e);
			}
			return kept;
		}
	} // namespace

	std::vector<counted_entry> counting_entries(year_month_day day, std::vector<entry_view> entries,
	                                            const time_zone* zone)
	{
		const auto                 kept = counting(day, std::move(entries), zone);
		std::vector<counted_entry> out;
		out.reserve(kept.size());
		for(std::size_t i = 0; i < kept.size(); ++i)
		{
			out.push_back(counted_entry{.id = kept[i].id, .arrival = i % 2 == 0});
		}
		return out;
	}

	std::vector<labelled_entry> label_entries(year_month_day day, const std::vector<entry_view>& entries,
	                                          const time_zone*                        zone,
	                                          const std::map<long long, std::string>& added_by,
	                                          const std::map<long long, std::string>& set_aside_reasons)
	{
		std::map<long long, bool> counted;
		for(const auto& c: counting_entries(day, entries, zone))
		{
			counted.emplace(c.id, c.arrival);
		}

		const auto [start, end] = day_bounds(day, zone);
		std::vector<entry_view> on_day;
		for(const auto& e: entries)
		{
			if(e.at >= start && e.at < end)
			{
				on_day.push_back(e);
			}
		}
		std::ranges::sort(on_day, {}, [](const entry_view& e) { return std::tuple{e.at, e.id}; });

		const auto look_up = [](const std::map<long long, std::string>& from, long long id) {
			const auto found = from.find(id);
			return found == from.end() ? std::string{} : found->second;
		};

		std::vector<labelled_entry> out;
		out.reserve(on_day.size());
		for(const auto& e: on_day)
		{
			labelled_entry l{.id = e.id, .at = e.at, .correction = !e.terminal};
			if(e.voided)
			{
				l.kind   = entry_kind::set_aside;
				l.reason = look_up(set_aside_reasons, e.id);
			}
			else if(const auto found = counted.find(e.id); found != counted.end())
			{
				l.kind = found->second ? entry_kind::signed_in : entry_kind::signed_out;
			}
			else
			{
				l.kind = entry_kind::pressed_again;
			}
			if(l.correction)
			{
				l.added_by = look_up(added_by, e.id);
			}
			out.push_back(std::move(l));
		}
		return out;
	}

	day_record derive_day(year_month_day day, std::vector<entry_view> entries, sys_seconds now,
	                      const time_zone* zone)
	{
		const auto kept = counting(day, std::move(entries), zone);

		day_record record{.day = day};
		for(std::size_t i = 0; i + 1 < kept.size(); i += 2)
		{
			record.visits.push_back(visit{.arrived = kept[i].at, .left = kept[i + 1].at});
			// sys_seconds are instants, so this is real elapsed time however
			// the wall clock moved in between.
			record.counted += kept[i + 1].at - kept[i].at;
		}

		if(kept.size() % 2 == 1)
		{
			// The unpaired last arrival. Its length is unknown, so it adds
			// nothing; whether it is "still here" or "forgot" is whether the
			// day has ended (spec §3: no student stays past midnight).
			record.visits.push_back(visit{.arrived = kept.back().at});
			const auto end = day_bounds(day, zone).second;
			if(now < end)
			{
				record.open = true;
			}
			else
			{
				record.forgot_sign_out = true;
			}
		}
		return record;
	}

	std::vector<day_record> derive_days(const std::vector<entry_view>& entries, sys_seconds now,
	                                    const time_zone* zone)
	{
		std::set<std::chrono::sys_days> touched;
		for(const auto& e: entries)
		{
			touched.insert(std::chrono::sys_days{local_day(e.at, zone)});
		}
		std::vector<day_record> out;
		out.reserve(touched.size());
		for(const auto day: touched)
		{
			out.push_back(derive_day(year_month_day{day}, entries, now, zone));
		}
		return out;
	}

	totals sum(const std::vector<day_record>& days)
	{
		totals t;
		for(const auto& day: days)
		{
			t.hours += day.counted;
			if(!day.visits.empty())
			{
				++t.days;
			}
			if(day.forgot_sign_out)
			{
				++t.unknown_days;
			}
		}
		return t;
	}
} // namespace attendance
