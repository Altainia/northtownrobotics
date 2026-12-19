#include "attendance/schedule_db.hpp"

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/Exception.h>
#include <Wt/Dbo/Transaction.h>

#include <algorithm>
#include <iostream>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>

#include "attendance/team_clock.hpp"
#include "db/immediate_transaction.hpp"

namespace attendance
{
	namespace
	{
		// Raw SQL throughout, as attendance_db: the mapping in records.hpp is
		// the schema, and nothing here goes through Wt::Dbo's object cache.

		using meeting_row    = std::tuple<long long, std::string, int, int>;
		using schedule_row   = std::tuple<long long, std::string, int>;
		using assignment_row = std::tuple<long long, std::string>;

		constexpr const char* meeting_columns = "select id, day, start_minute, end_minute from attendance_meeting ";

		meeting to_meeting(const meeting_row& row)
		{
			const auto& [id, day, start, end] = row;
			return meeting{.id    = id,
			               .day   = parse_iso_day(day).value_or(year_month_day{}),
			               .start = std::chrono::minutes{start},
			               .end   = std::chrono::minutes{end}};
		}

		schedule_entry to_schedule(const schedule_row& row)
		{
			const auto& [id, name, threshold] = row;
			return schedule_entry{.id = id, .name = name, .threshold = threshold};
		}

		std::vector<meeting> read_meetings(Wt::Dbo::Session& session, long long schedule_id)
		{
			std::vector<meeting> out;
			for(const auto& row: session
			                       .query<meeting_row>(std::string{meeting_columns} +
			                                           "where schedule_id = ? order by day, start_minute, id")
			                       .bind(schedule_id)
			                       .resultList())
			{
				out.push_back(to_meeting(row));
			}
			return out;
		}

		std::optional<meeting> read_one_meeting(Wt::Dbo::Session& session, long long schedule_id,
		                                        const std::string& order)
		{
			for(const auto& row: session
			                       .query<meeting_row>(std::string{meeting_columns} + "where schedule_id = ? order by " +
			                                           order + " limit 1")
			                       .bind(schedule_id)
			                       .resultList())
			{
				return to_meeting(row);
			}
			return std::nullopt;
		}

		std::optional<schedule_entry> read_schedule(Wt::Dbo::Session& session, long long id)
		{
			for(const auto& row:
			    session.query<schedule_row>("select id, name, threshold from attendance_schedule where id = ?")
			      .bind(id)
			      .resultList())
			{
				return to_schedule(row);
			}
			return std::nullopt;
		}

		bool name_taken(Wt::Dbo::Session& session, const std::string& key, long long except_id)
		{
			return session.query<long long>("select count(*) from attendance_schedule where name_key = ? and id <> ?")
			         .bind(key)
			         .bind(except_id)
			         .resultValue() > 0;
		}

		std::optional<year_month_day> assigned_from(Wt::Dbo::Session& session, long long schedule_id,
		                                            long long user_id)
		{
			for(const auto& day:
			    session
			      .query<std::string>(
			        "select from_day from attendance_schedule_student where schedule_id = ? and user_id = ?")
			      .bind(schedule_id)
			      .bind(user_id)
			      .resultList())
			{
				return parse_iso_day(day).value_or(year_month_day{});
			}
			return std::nullopt;
		}

		// The team's zone, or null while it is unset (nothing can be checked).
		const time_zone* zone_or_null()
		{
			return team_zone().value_or(nullptr);
		}

		std::optional<schedule_error> meeting_times_refusal(const meeting& m)
		{
			if(!m.day.ok())
			{
				return schedule_error::bad_date;
			}
			if(const auto refused = meeting_refusal(m); refused.has_value())
			{
				return refused;
			}
			if(collapses(m, zone_or_null()))
			{
				return schedule_error::bad_times;
			}
			return std::nullopt;
		}

		void insert_meeting(Wt::Dbo::Session& session, long long schedule_id, const meeting& m)
		{
			session
			  .execute("insert into attendance_meeting (version, schedule_id, day, start_minute, end_minute) "
			           "values (0, ?, ?, ?, ?)")
			  .bind(schedule_id)
			  .bind(iso_day(m.day))
			  .bind(static_cast<int>(m.start.count()))
			  .bind(static_cast<int>(m.end.count()));
		}

		using window_row = meeting_row;

		std::vector<extra_credit> read_windows(Wt::Dbo::Session& session, long long schedule_id)
		{
			std::vector<extra_credit> out;
			for(const auto& row: session
			                       .query<window_row>("select id, day, start_minute, end_minute from "
			                                          "attendance_extra_credit where schedule_id = ? "
			                                          "order by day, start_minute, id")
			                       .bind(schedule_id)
			                       .resultList())
			{
				const auto m = to_meeting(row);
				out.push_back(extra_credit{.id = m.id, .day = m.day, .start = m.start, .end = m.end});
			}
			return out;
		}

		// Wall times in order and not collapsed by the spring change.
		std::optional<schedule_error> window_times_refusal(const extra_credit& w)
		{
			if(!w.day.ok())
			{
				return schedule_error::bad_date;
			}
			const meeting shape{.id = w.id, .day = w.day, .start = w.start, .end = w.end};
			if(meeting_refusal(shape).has_value() || collapses(shape, zone_or_null()))
			{
				return schedule_error::window_bad_times;
			}
			return std::nullopt;
		}

		long long last_id(Wt::Dbo::Session& session)
		{
			return session.query<long long>("select last_insert_rowid()").resultValue();
		}

		// One write: the lock first (nullopt inside an open transaction:
		// `failed`, nothing written), the body under it, a refusal rolled
		// back, an exception logged, rolled back and answered `failed`.
		template<class Result, class Body>
		Result in_write(db::immediate_sqlite3& conn, Wt::Dbo::Session& session, const Result& failed,
		                std::string_view what, Body&& body)
		{
			auto guard = db::begin_immediate(conn, session);
			if(!guard)
			{
				return failed;
			}
			try
			{
				Result result = body();
				if(!result.has_value())
				{
					guard->rollback();
					return result;
				}
				guard->commit();
				return result;
			}
			catch(const Wt::Dbo::Exception& e)
			{
				std::cerr << "attendance: schedule_db::" << what << " failed: " << e.what() << "\n";
				guard->rollback();
				return failed;
			}
		}

		template<class T>
		std::expected<T, schedule_error> refuse(schedule_error e)
		{
			return std::unexpected(e);
		}
	} // namespace

	schedule_db::schedule_db(attendance_db& store, person_lookup people): m_store{store}, m_people{std::move(people)}
	{
	}

	std::vector<schedule_summary> schedule_db::schedules()
	{
		Wt::Dbo::Transaction          t{dbo()};
		std::vector<schedule_summary> out;
		for(const auto& row:
		    dbo()
		      .query<schedule_row>("select id, name, threshold from attendance_schedule order by name_key, id")
		      .resultList())
		{
			schedule_summary s{.schedule = to_schedule(row)};
			s.first    = read_one_meeting(dbo(), s.schedule.id, "day, start_minute, id");
			s.last     = read_one_meeting(dbo(), s.schedule.id, "day desc, start_minute desc, id desc");
			s.students = static_cast<int>(
			  dbo()
			    .query<long long>("select count(*) from attendance_schedule_student where schedule_id = ?")
			    .bind(s.schedule.id)
			    .resultValue());
			out.push_back(std::move(s));
		}
		t.commit();
		return out;
	}

	std::optional<schedule_entry> schedule_db::find(long long id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 found = read_schedule(dbo(), id);
		t.commit();
		return found;
	}

	std::vector<meeting> schedule_db::meetings_of(long long schedule_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 out = read_meetings(dbo(), schedule_id);
		t.commit();
		return out;
	}

	std::vector<assignment> schedule_db::assignments_of(long long schedule_id)
	{
		Wt::Dbo::Transaction    t{dbo()};
		std::vector<assignment> out;
		for(const auto& [user_id, from]:
		    dbo()
		      .query<assignment_row>("select user_id, from_day from attendance_schedule_student "
		                             "where schedule_id = ? order by user_id")
		      .bind(schedule_id)
		      .resultList())
		{
			out.push_back(assignment{.user_id = user_id, .from = parse_iso_day(from).value_or(year_month_day{})});
		}
		t.commit();
		return out;
	}

	std::vector<std::pair<schedule_entry, assignment>> schedule_db::assignments_for(long long user_id)
	{
		using row = std::tuple<long long, std::string, int, std::string>;
		Wt::Dbo::Transaction                               t{dbo()};
		std::vector<std::pair<schedule_entry, assignment>> out;
		for(const auto& [id, name, threshold, from]:
		    dbo()
		      .query<row>("select s.id, s.name, s.threshold, a.from_day from attendance_schedule_student a "
		                  "join attendance_schedule s on s.id = a.schedule_id where a.user_id = ? "
		                  "order by s.name_key, s.id")
		      .bind(user_id)
		      .resultList())
		{
			out.emplace_back(schedule_entry{.id = id, .name = name, .threshold = threshold},
			                 assignment{.user_id = user_id, .from = parse_iso_day(from).value_or(year_month_day{})});
		}
		t.commit();
		return out;
	}

	std::expected<long long, schedule_error> schedule_db::create(std::string_view typed_name,
	                                                             std::string_view typed_threshold)
	{
		const auto name = schedule_name_from(typed_name);
		if(!name.has_value())
		{
			return refuse<long long>(name.error());
		}
		const auto threshold = threshold_from(typed_threshold);
		if(!threshold.has_value())
		{
			return refuse<long long>(threshold.error());
		}
		const auto key = name_key(*name);
		return in_write(conn(), dbo(), refuse<long long>(schedule_error::failed), "create",
		                [&]() -> std::expected<long long, schedule_error> {
			                if(name_taken(dbo(), key, 0))
			                {
				                return refuse<long long>(schedule_error::name_taken);
			                }
			                dbo()
			                  .execute("insert into attendance_schedule (version, name, name_key, threshold) "
			                           "values (0, ?, ?, ?)")
			                  .bind(*name)
			                  .bind(key)
			                  .bind(*threshold);
			                return last_id(dbo());
		                });
	}

	std::expected<void, schedule_error> schedule_db::update(long long id, std::string_view typed_name,
	                                                        std::string_view typed_threshold)
	{
		const auto name = schedule_name_from(typed_name);
		if(!name.has_value())
		{
			return refuse<void>(name.error());
		}
		const auto threshold = threshold_from(typed_threshold);
		if(!threshold.has_value())
		{
			return refuse<void>(threshold.error());
		}
		const auto key = name_key(*name);
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "update",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                if(name_taken(dbo(), key, id))
			                {
				                return refuse<void>(schedule_error::name_taken);
			                }
			                dbo()
			                  .execute("update attendance_schedule set name = ?, name_key = ?, threshold = ?, "
			                           "version = version + 1 where id = ?")
			                  .bind(*name)
			                  .bind(key)
			                  .bind(*threshold)
			                  .bind(id);
			                return {};
		                });
	}

	std::expected<void, schedule_error> schedule_db::remove(long long id)
	{
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "remove",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                dbo().execute("delete from attendance_schedule_student where schedule_id = ?").bind(id);
			                dbo().execute("delete from attendance_meeting where schedule_id = ?").bind(id);
			                dbo().execute("delete from attendance_extra_credit where schedule_id = ?").bind(id);
			                dbo().execute("delete from attendance_schedule where id = ?").bind(id);
			                return {};
		                });
	}

	std::expected<long long, schedule_error> schedule_db::add_meeting(long long schedule_id, const meeting& m)
	{
		if(const auto refused = meeting_times_refusal(m); refused.has_value())
		{
			return refuse<long long>(*refused);
		}
		return in_write(conn(), dbo(), refuse<long long>(schedule_error::failed), "add_meeting",
		                [&]() -> std::expected<long long, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<long long>(schedule_error::not_found);
			                }
			                const auto existing = read_meetings(dbo(), schedule_id);
			                if(existing.size() >= meetings_per_schedule_max)
			                {
				                return refuse<long long>(schedule_error::too_many_meetings);
			                }
			                if(first_overlap(m, existing).has_value())
			                {
				                return refuse<long long>(schedule_error::overlaps);
			                }
			                insert_meeting(dbo(), schedule_id, m);
			                return last_id(dbo());
		                });
	}

	std::expected<pattern_added, schedule_error> schedule_db::add_pattern(long long schedule_id, const pattern& p)
	{
		using result = std::expected<pattern_added, schedule_error>;
		return in_write(
		  conn(), dbo(), result{std::unexpected(schedule_error::failed)}, "add_pattern", [&]() -> result {
			  if(!read_schedule(dbo(), schedule_id).has_value())
			  {
				  return std::unexpected(schedule_error::not_found);
			  }
			  // Planned again over what is there now, whatever the
			  // preview counted. A date the spring change empties is
			  // skipped (no_time), not the whole pattern refused: it
			  // is one date of many.
			  const auto plan = plan_pattern(p, read_meetings(dbo(), schedule_id), zone_or_null());
			  if(!plan.has_value())
			  {
				  return std::unexpected(plan.error());
			  }
			  for(const auto& m: plan->to_add)
			  {
				  insert_meeting(dbo(), schedule_id, m);
			  }
			  return pattern_added{
			    .added = static_cast<int>(plan->to_add.size()), .skipped = plan->skipped, .no_time = plan->no_time};
		  });
	}

	std::expected<void, schedule_error> schedule_db::update_meeting(long long schedule_id, const meeting& m)
	{
		if(const auto refused = meeting_times_refusal(m); refused.has_value())
		{
			return refuse<void>(*refused);
		}
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "update_meeting",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                const auto existing = read_meetings(dbo(), schedule_id);
			                if(std::ranges::none_of(existing, [&](const meeting& e) { return e.id == m.id; }))
			                {
				                return refuse<void>(schedule_error::meeting_gone);
			                }
			                if(first_overlap(m, existing, m.id).has_value())
			                {
				                return refuse<void>(schedule_error::overlaps);
			                }
			                dbo()
			                  .execute("update attendance_meeting set day = ?, start_minute = ?, end_minute = ?, "
			                           "version = version + 1 where id = ? and schedule_id = ?")
			                  .bind(iso_day(m.day))
			                  .bind(static_cast<int>(m.start.count()))
			                  .bind(static_cast<int>(m.end.count()))
			                  .bind(m.id)
			                  .bind(schedule_id);
			                return {};
		                });
	}

	std::expected<void, schedule_error> schedule_db::remove_meeting(long long schedule_id, long long meeting_id)
	{
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "remove_meeting",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                const auto there = dbo()
			                                     .query<long long>("select count(*) from attendance_meeting "
			                                                       "where id = ? and schedule_id = ?")
			                                     .bind(meeting_id)
			                                     .bind(schedule_id)
			                                     .resultValue();
			                if(there == 0)
			                {
				                return refuse<void>(schedule_error::meeting_gone);
			                }
			                dbo()
			                  .execute("delete from attendance_meeting where id = ? and schedule_id = ?")
			                  .bind(meeting_id)
			                  .bind(schedule_id);
			                return {};
		                });
	}

	std::vector<extra_credit> schedule_db::extra_credit_of(long long schedule_id)
	{
		Wt::Dbo::Transaction t{dbo()};
		auto                 out = read_windows(dbo(), schedule_id);
		t.commit();
		return out;
	}

	std::expected<long long, schedule_error> schedule_db::add_extra_credit(long long           schedule_id,
	                                                                       const extra_credit& w)
	{
		if(const auto refused = window_times_refusal(w); refused.has_value())
		{
			return refuse<long long>(*refused);
		}
		return in_write(conn(), dbo(), refuse<long long>(schedule_error::failed), "add_extra_credit",
		                [&]() -> std::expected<long long, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<long long>(schedule_error::not_found);
			                }
			                if(read_windows(dbo(), schedule_id).size() >= static_cast<std::size_t>(extra_credit_max))
			                {
				                return refuse<long long>(schedule_error::too_many_windows);
			                }
			                if(all_inside_meetings(w, read_meetings(dbo(), schedule_id)))
			                {
				                return refuse<long long>(schedule_error::all_in_meetings);
			                }
			                dbo()
			                  .execute("insert into attendance_extra_credit (version, schedule_id, day, "
			                           "start_minute, end_minute) values (0, ?, ?, ?, ?)")
			                  .bind(schedule_id)
			                  .bind(iso_day(w.day))
			                  .bind(static_cast<int>(w.start.count()))
			                  .bind(static_cast<int>(w.end.count()));
			                return last_id(dbo());
		                });
	}

	std::expected<void, schedule_error> schedule_db::update_extra_credit(long long           schedule_id,
	                                                                     const extra_credit& w)
	{
		if(const auto refused = window_times_refusal(w); refused.has_value())
		{
			return refuse<void>(*refused);
		}
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "update_extra_credit",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                const auto existing = read_windows(dbo(), schedule_id);
			                if(std::ranges::none_of(existing, [&](const extra_credit& e) { return e.id == w.id; }))
			                {
				                return refuse<void>(schedule_error::window_gone);
			                }
			                if(all_inside_meetings(w, read_meetings(dbo(), schedule_id)))
			                {
				                return refuse<void>(schedule_error::all_in_meetings);
			                }
			                dbo()
			                  .execute("update attendance_extra_credit set day = ?, start_minute = ?, "
			                           "end_minute = ?, version = version + 1 where id = ? and schedule_id = ?")
			                  .bind(iso_day(w.day))
			                  .bind(static_cast<int>(w.start.count()))
			                  .bind(static_cast<int>(w.end.count()))
			                  .bind(w.id)
			                  .bind(schedule_id);
			                return {};
		                });
	}

	std::expected<void, schedule_error> schedule_db::remove_extra_credit(long long schedule_id, long long window_id)
	{
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "remove_extra_credit",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                const auto there = dbo()
			                                     .query<long long>("select count(*) from attendance_extra_credit "
			                                                       "where id = ? and schedule_id = ?")
			                                     .bind(window_id)
			                                     .bind(schedule_id)
			                                     .resultValue();
			                if(there == 0)
			                {
				                return refuse<void>(schedule_error::window_gone);
			                }
			                dbo()
			                  .execute("delete from attendance_extra_credit where id = ? and schedule_id = ?")
			                  .bind(window_id)
			                  .bind(schedule_id);
			                return {};
		                });
	}

	std::expected<int, assign_refused> schedule_db::assign(long long                     schedule_id,
	                                                       const std::vector<long long>& users, year_month_day from)
	{
		using result       = std::expected<int, assign_refused>;
		const auto refused = [](schedule_error e, long long user_id = 0) -> result {
			return std::unexpected(assign_refused{.error = e, .user_id = user_id});
		};
		if(!from.ok())
		{
			return refused(schedule_error::bad_date);
		}
		return in_write(conn(), dbo(), refused(schedule_error::failed), "assign", [&]() -> result {
			if(!read_schedule(dbo(), schedule_id).has_value())
			{
				return refused(schedule_error::not_found);
			}
			// Every role read under the lock, before anything is written: a
			// role change either committed before this (and is seen here) or
			// waits, and its hook then deletes what this wrote.
			for(const auto user_id: users)
			{
				const auto who = m_people ? m_people(user_id) : std::nullopt;
				if(!who.has_value() || !who->student)
				{
					return refused(schedule_error::not_a_student, user_id);
				}
			}
			int                           added = 0;
			std::unordered_set<long long> seen;
			for(const auto user_id: users)
			{
				if(!seen.insert(user_id).second || assigned_from(dbo(), schedule_id, user_id).has_value())
				{
					continue;
				}
				dbo()
				  .execute("insert into attendance_schedule_student (version, schedule_id, user_id, from_day) "
				           "values (0, ?, ?, ?)")
				  .bind(schedule_id)
				  .bind(user_id)
				  .bind(iso_day(from));
				++added;
			}
			return added;
		});
	}

	std::expected<void, schedule_error> schedule_db::change_from(long long schedule_id, long long user_id,
	                                                             year_month_day from)
	{
		if(!from.ok())
		{
			return refuse<void>(schedule_error::bad_date);
		}
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "change_from",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                if(!assigned_from(dbo(), schedule_id, user_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_assigned);
			                }
			                dbo()
			                  .execute("update attendance_schedule_student set from_day = ?, version = version + 1 "
			                           "where schedule_id = ? and user_id = ?")
			                  .bind(iso_day(from))
			                  .bind(schedule_id)
			                  .bind(user_id);
			                return {};
		                });
	}

	std::expected<void, schedule_error> schedule_db::unassign(long long schedule_id, long long user_id)
	{
		return in_write(conn(), dbo(), refuse<void>(schedule_error::failed), "unassign",
		                [&]() -> std::expected<void, schedule_error> {
			                if(!read_schedule(dbo(), schedule_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_found);
			                }
			                if(!assigned_from(dbo(), schedule_id, user_id).has_value())
			                {
				                return refuse<void>(schedule_error::not_assigned);
			                }
			                dbo()
			                  .execute("delete from attendance_schedule_student where schedule_id = ? and user_id = ?")
			                  .bind(schedule_id)
			                  .bind(user_id);
			                return {};
		                });
	}
} // namespace attendance
