#include "attendance/lettering.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <map>
#include <tuple>

namespace attendance
{
	namespace
	{
		using std::chrono::seconds;

		seconds overlap(sys_seconds a_start, sys_seconds a_end, sys_seconds b_start, sys_seconds b_end)
		{
			const auto start = std::max(a_start, b_start);
			const auto end   = std::min(a_end, b_end);
			return end > start ? std::chrono::duration_cast<seconds>(end - start) : seconds{0};
		}

		// floor(n / d) for d > 0 and n >= 0.
		int floor_percent(long long part, long long whole)
		{
			return static_cast<int>(100 * part / whole);
		}

		// ceil(n / d) for d > 0, n of either sign.
		long long ceil_div(long long n, long long d)
		{
			const long long q = n / d;
			return (n % d > 0) ? q + 1 : q;
		}

		long long secs(seconds s)
		{
			return s.count();
		}

		meeting_phase phase_of(const meeting_window& w, sys_seconds now)
		{
			if(w.end <= now)
			{
				return meeting_phase::ended;
			}
			return w.start <= now ? meeting_phase::in_progress : meeting_phase::to_come;
		}

		// The day's record, derived once per date.
		const day_record& day_of(std::map<year_month_day, day_record>& days, year_month_day day,
		                         const std::vector<entry_view>& entries, sys_seconds now, const time_zone* zone)
		{
			auto found = days.find(day);
			if(found == days.end())
			{
				found = days.emplace(day, derive_day(day, entries, now, zone)).first;
			}
			return found->second;
		}

		// `pieces` less [start, end): each piece cut where it meets it.
		std::vector<meeting_window> cut(const std::vector<meeting_window>& pieces, sys_seconds start, sys_seconds end)
		{
			std::vector<meeting_window> out;
			for(const auto& p: pieces)
			{
				if(end <= p.start || p.end <= start)
				{
					out.push_back(p);
					continue;
				}
				if(p.start < start)
				{
					out.push_back(meeting_window{.start = p.start, .end = start});
				}
				if(end < p.end)
				{
					out.push_back(meeting_window{.start = end, .end = p.end});
				}
			}
			return out;
		}

		// The rank of a standing in the at-risk order, worst first.
		int rank_of(standing s)
		{
			switch(s)
			{
			case standing::cant_reach:
			case standing::not_met:
				return 0;
			case standing::close:
				return 1;
			case standing::on_track:
				return 2;
			case standing::met:
				return 3;
			case standing::no_meetings:
				return 4;
			}
			return 4;
		}
	} // namespace

	meeting_window window_of(const meeting& m, const time_zone* zone)
	{
		const auto midnight = std::chrono::local_days{m.day};
		const auto start    = zone->to_sys(midnight + m.start, std::chrono::choose::earliest);
		const auto end      = zone->to_sys(midnight + m.end, std::chrono::choose::earliest);
		return meeting_window{.start = std::chrono::floor<seconds>(start), .end = std::chrono::floor<seconds>(end)};
	}

	meeting_credit credit_for(const meeting_window& w, const day_record& day, sys_seconds now)
	{
		meeting_credit result;
		for(const auto& v: day.visits)
		{
			if(v.left.has_value())
			{
				result.credited += overlap(v.arrived, *v.left, w.start, w.end);
			}
			else if(day.forgot_sign_out)
			{
				// Its length is unknown: nothing until a coach corrects the
				// day. It touches only a meeting it began before the end of.
				if(v.arrived < w.end)
				{
					result.needs_sign_out = true;
				}
			}
			else if(w.end <= now)
			{
				// Still in the building after the meeting ended: there
				// throughout, up to its end.
				result.credited += overlap(v.arrived, w.end, w.start, w.end);
			}
		}
		return result;
	}

	bool meeting_result::absent() const
	{
		return phase == meeting_phase::ended && credited == seconds{0} && !needs_sign_out;
	}

	int meeting_result::share_percent() const
	{
		if(phase != meeting_phase::ended || length <= seconds{0})
		{
			return 0;
		}
		return floor_percent(secs(credited), secs(length));
	}

	std::vector<meeting_result> results_for(const std::vector<meeting>& meetings, year_month_day from,
	                                        const std::vector<entry_view>& entries, sys_seconds now,
	                                        const time_zone* zone)
	{
		std::vector<meeting> chosen;
		std::ranges::copy_if(meetings, std::back_inserter(chosen), [from](const meeting& m) { return m.day >= from; });
		std::ranges::sort(chosen, {}, [](const meeting& m) { return std::tuple{m.day, m.start, m.id}; });

		std::map<year_month_day, day_record> days;
		std::vector<meeting_result>          results;
		results.reserve(chosen.size());
		for(const auto& m: chosen)
		{
			meeting_result r{.m = m, .window = window_of(m, zone)};
			r.length = std::chrono::duration_cast<seconds>(r.window.end - r.window.start);
			r.phase  = phase_of(r.window, now);
			if(r.phase == meeting_phase::ended)
			{
				const auto credit = credit_for(r.window, day_of(days, m.day, entries, now, zone), now);
				r.credited        = credit.credited;
				r.needs_sign_out  = credit.needs_sign_out;
			}
			results.push_back(r);
		}
		return results;
	}

	meeting_window window_of(const extra_credit& w, const time_zone* zone)
	{
		return window_of(meeting{.id = w.id, .day = w.day, .start = w.start, .end = w.end}, zone);
	}

	std::vector<extra_result> extra_results_for(const std::vector<extra_credit>& windows,
	                                            const std::vector<meeting>& meetings, year_month_day from,
	                                            const std::vector<entry_view>& entries, sys_seconds now,
	                                            const time_zone* zone)
	{
		std::vector<extra_credit> chosen;
		std::ranges::copy_if(windows, std::back_inserter(chosen),
		                     [from](const extra_credit& w) { return w.day >= from; });
		std::ranges::sort(chosen, {}, [](const extra_credit& w) { return std::tuple{w.day, w.start, w.id}; });

		std::map<year_month_day, day_record> days;
		std::vector<extra_result>            results;
		results.reserve(chosen.size());
		for(std::size_t i = 0; i < chosen.size(); ++i)
		{
			const auto&  w = chosen[i];
			extra_result r{.w = w, .window = window_of(w, zone)};
			r.phase = phase_of(r.window, now);

			std::vector<meeting_window> left{r.window};
			for(const auto& m: meetings)
			{
				if(m.day == w.day)
				{
					const auto mw = window_of(m, zone);
					left          = cut(left, mw.start, mw.end);
				}
			}
			r.inside_meetings = left.empty();
			// Earlier windows that day come before this one in `chosen`.
			for(std::size_t j = i; j-- > 0 && chosen[j].day == w.day;)
			{
				const auto& earlier = results[j].window;
				left                = cut(left, earlier.start, earlier.end);
			}

			if(r.phase == meeting_phase::ended)
			{
				const auto& day = day_of(days, w.day, entries, now, zone);
				for(const auto& piece: left)
				{
					const auto credit = credit_for(piece, day, now);
					r.earned += credit.credited;
					r.needs_sign_out = r.needs_sign_out || credit.needs_sign_out;
				}
			}
			results.push_back(r);
		}
		return results;
	}

	figures figures_of(const std::vector<meeting_result>& results, const std::vector<extra_result>& extras)
	{
		auto f = figures_of(results);
		for(const auto& x: extras)
		{
			if(x.phase != meeting_phase::ended)
			{
				continue;
			}
			f.credited += x.earned;
			f.extra_credited += x.earned;
			if(x.needs_sign_out)
			{
				++f.extra_needs_sign_out;
			}
		}
		return f;
	}

	std::optional<day_span> days_spanned(const std::vector<meeting>&      meetings,
	                                     const std::vector<extra_credit>& windows, std::optional<day_span> so_far)
	{
		const auto take = [&so_far](year_month_day day) {
			if(!so_far.has_value())
			{
				so_far = day_span{.first = day, .last = day};
				return;
			}
			if(std::chrono::sys_days{day} < std::chrono::sys_days{so_far->first})
			{
				so_far->first = day;
			}
			if(std::chrono::sys_days{day} > std::chrono::sys_days{so_far->last})
			{
				so_far->last = day;
			}
		};
		for(const auto& m: meetings)
		{
			take(m.day);
		}
		for(const auto& w: windows)
		{
			take(w.day);
		}
		return so_far;
	}

	figures figures_of(const std::vector<meeting_result>& results)
	{
		figures f;
		for(const auto& r: results)
		{
			if(r.phase == meeting_phase::ended)
			{
				f.scheduled_so_far += r.length;
				f.credited += r.credited;
				++f.ended;
				if(r.needs_sign_out)
				{
					++f.needs_sign_out;
				}
			}
			else
			{
				f.still_to_come += r.length;
				++f.to_come;
			}
		}
		return f;
	}

	std::optional<int> so_far_percent(const figures& f)
	{
		if(f.ended == 0 || f.scheduled_so_far <= seconds{0})
		{
			return std::nullopt;
		}
		return floor_percent(secs(f.credited), secs(f.scheduled_so_far));
	}

	std::optional<int> best_possible_percent(const figures& f)
	{
		const auto total = secs(f.scheduled_so_far) + secs(f.still_to_come);
		if(total <= 0)
		{
			return std::nullopt;
		}
		return floor_percent(secs(f.credited) + secs(f.still_to_come), total);
	}

	std::optional<int> needs_percent(const figures& f, int threshold)
	{
		const auto left = secs(f.still_to_come);
		if(left <= 0)
		{
			return std::nullopt;
		}
		const auto total = secs(f.scheduled_so_far) + left;
		return static_cast<int>(ceil_div(threshold * total - 100 * secs(f.credited), left));
	}

	standing standing_of(const figures& f, int threshold)
	{
		const long long scheduled = secs(f.scheduled_so_far);
		const long long credited  = secs(f.credited);
		const long long left      = secs(f.still_to_come);
		const long long total     = scheduled + left;
		const long long goal      = threshold * total;
		if(total <= 0)
		{
			return standing::no_meetings;
		}
		if(left == 0)
		{
			return 100 * credited >= goal ? standing::met : standing::not_met;
		}
		if(100 * credited >= goal)
		{
			return standing::met;
		}
		if(100 * (credited + left) < goal)
		{
			return standing::cant_reach;
		}
		if(goal - 100 * credited > 90 * left)
		{
			return standing::close;
		}
		return standing::on_track;
	}

	std::string_view standing_label(standing s)
	{
		switch(s)
		{
		case standing::no_meetings:
			return "No meetings";
		case standing::cant_reach:
			return "Can't reach";
		case standing::close:
			return "Close";
		case standing::on_track:
			return "On track";
		case standing::met:
			return "Met";
		case standing::not_met:
			return "Not met";
		}
		return "";
	}

	std::string_view standing_slug(standing s)
	{
		switch(s)
		{
		case standing::no_meetings:
			return "none";
		case standing::cant_reach:
			return "cant-reach";
		case standing::close:
			return "close";
		case standing::on_track:
			return "on-track";
		case standing::met:
			return "met";
		case standing::not_met:
			return "not-met";
		}
		return "";
	}

	bool is_behind(standing s)
	{
		return s == standing::close || s == standing::cant_reach || s == standing::not_met;
	}

	std::vector<std::pair<standing, int>> standing_counts(const std::vector<standing>& standings)
	{
		constexpr std::array order{standing::close,    standing::cant_reach, standing::not_met,
		                           standing::on_track, standing::met,        standing::no_meetings};

		std::vector<std::pair<standing, int>> out;
		for(const auto s: order)
		{
			const auto n = static_cast<int>(std::ranges::count(standings, s));
			if(n > 0)
			{
				out.emplace_back(s, n);
			}
		}
		return out;
	}

	bool at_risk_drawn_open(const std::vector<std::pair<standing, int>>& counts)
	{
		// standing_counts leaves out a standing with none, so present is enough.
		return std::ranges::contains(counts, standing::close, &std::pair<standing, int>::first);
	}

	std::string standing_text(standing s, const figures& f, int threshold)
	{
		std::string text{standing_label(s)};
		if(s == standing::close)
		{
			if(const auto needs = needs_percent(f, threshold))
			{
				text += std::format(" — needs {}% of what's left", *needs);
			}
		}
		return text;
	}

	std::string needs_text(const figures& f, int threshold)
	{
		const auto needs = needs_percent(f, threshold);
		if(!needs.has_value())
		{
			return "—";
		}
		if(*needs > 100)
		{
			return "More than is left";
		}
		if(*needs <= 0)
		{
			return "Nothing more";
		}
		return std::format("{}%", *needs);
	}

	std::vector<std::optional<int>> running_percent(const std::vector<meeting_result>& results)
	{
		return running_percent(results, {});
	}

	std::vector<std::optional<int>> running_percent(const std::vector<meeting_result>& results,
	                                                const std::vector<extra_result>&   extras)
	{
		// Each ended window's earned seconds, at the index of the meeting it
		// joins.
		std::vector<long long> extra_at(results.size(), 0);
		for(const auto& x: extras)
		{
			if(x.phase != meeting_phase::ended)
			{
				continue;
			}
			std::optional<std::size_t> joins;
			for(std::size_t i = 0; i < results.size(); ++i)
			{
				if(results[i].phase != meeting_phase::ended)
				{
					continue;
				}
				joins = i;
				if(results[i].m.day >= x.w.day)
				{
					break;
				}
			}
			if(joins.has_value())
			{
				extra_at[*joins] += secs(x.earned);
			}
		}

		std::vector<std::optional<int>> out;
		out.reserve(results.size());
		long long scheduled = 0;
		long long credited  = 0;
		for(std::size_t i = 0; i < results.size(); ++i)
		{
			const auto& r = results[i];
			if(r.phase != meeting_phase::ended)
			{
				out.emplace_back(std::nullopt);
				continue;
			}
			scheduled += secs(r.length);
			credited += secs(r.credited) + extra_at[i];
			out.emplace_back(scheduled > 0 ? std::optional<int>{floor_percent(credited, scheduled)} : std::nullopt);
		}
		return out;
	}

	void sort_worst_first(std::vector<risk_row>& rows, int threshold)
	{
		// Precomputed per row, so the comparison is cheap and consistent.
		struct keyed
		{
			int       rank;
			int       needs; // descending within Close: negated
			bool      no_so_far;
			int       so_far;
			risk_row* row;
		};
		std::vector<keyed> keys;
		keys.reserve(rows.size());
		for(auto& r: rows)
		{
			const auto so_far = so_far_percent(r.f);
			const auto needs  = r.s == standing::close ? needs_percent(r.f, threshold) : std::nullopt;
			keys.push_back(keyed{.rank      = rank_of(r.s),
			                     .needs     = needs.has_value() ? -*needs : 0,
			                     .no_so_far = !so_far.has_value(),
			                     .so_far    = so_far.value_or(0),
			                     .row       = &r});
		}
		std::ranges::stable_sort(keys, [](const keyed& a, const keyed& b) {
			return std::tie(a.rank, a.needs, a.no_so_far, a.so_far, a.row->name) <
			       std::tie(b.rank, b.needs, b.no_so_far, b.so_far, b.row->name);
		});
		std::vector<risk_row> sorted;
		sorted.reserve(rows.size());
		for(const auto& k: keys)
		{
			sorted.push_back(std::move(*k.row));
		}
		rows = std::move(sorted);
	}
} // namespace attendance
