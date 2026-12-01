#pragma once

// The fixture the attendance record's tests share (test_student_record_view.cpp
// and test_correct_day.cpp): one database, a root admin, a coach, two
// students, the team's zone set to Chicago and the clock at noon on Thursday
// 26 November 2026.

#include <Wt/Dbo/Session.h>
#include <Wt/Dbo/Transaction.h>
#include <Wt/Dbo/backend/Sqlite3.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <string>

#include "admin_test_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/student_record_view.hpp"
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"

namespace
{
	using namespace std::chrono;
	using namespace std::chrono_literals;

	const time_zone* chicago() { return locate_zone("America/Chicago"); }

	sys_seconds local(year_month_day day, hours h, minutes m = 0min)
	{
		return chicago()->to_sys(local_days{day} + h + m);
	}

	long long count_rows(const std::filesystem::path& path, const std::string& sql)
	{
		Wt::Dbo::Session raw;
		raw.setConnection(std::make_unique<Wt::Dbo::backend::Sqlite3>(path.string()));
		Wt::Dbo::Transaction t{raw};
		return raw.query<long long>(sql).resultValue();
	}

	struct record_fixture
	{
		editor_fixture            fixture{"student-record"};
		attendance::attendance_db store{fixture.db_path.string()};
		sys_seconds               now{local(2026y / November / 26, 12h)};
		long long                 root{0};
		long long                 coach{0};
		long long                 sam{0};
		long long                 ria{0};
		long long                 set_aside{0};

		record_fixture()
		{
			attendance::set_team_zone_name("America/Chicago");
			store.set_people(attendance::people_from(fixture.users));
			store.set_editors(attendance::editors_from(fixture.users));
			store.set_clock([this] { return now; });
			root  = fixture.users.create_user("root", "Root", auth::role::admin, auth::actor::system())->user_id;
			coach = fixture.users.create_user("cora", "Cora Coach", auth::role::coach, auth::actor::user(root))->user_id;
			sam   = fixture.users.create_user("sam", "Sam Student", auth::role::student, auth::actor::user(root))->user_id;
			ria   = fixture.users.create_user("ria", "Ria", auth::role::student, auth::actor::user(root))->user_id;
			sign_in(coach, auth::role::coach);
		}

		void sign_in(long long id, auth::role role)
		{
			fixture.session = auth::session_data{.logged_in    = true,
			                                     .user_id      = id,
			                                     .username     = "someone",
			                                     .display_name = "Someone",
			                                     .user_role    = role,
			                                     .capabilities = auth::capabilities_for(role)};
			// A signed-in session has a sign-in behind it; refresh_session checks.
			(void)fixture.users.create_session_token(fixture.session);
			if(fixture.users.is_attendance_editor(id))
			{
				fixture.session.capabilities |= auth::to_set(auth::capability::edit_attendance);
			}
		}

		void grant(long long who, bool granted = true)
		{
			REQUIRE(fixture.users.set_attendance_editor(auth::actor::user(root), who, granted));
		}

		long long press(long long who, sys_seconds at)
		{
			static int serial = 0;
			const auto n      = std::to_string(++serial);
			return store
			  .add_entry(attendance::new_entry{.user_id         = who,
			                                   .occurred_at     = at,
			                                   .received_at     = at + 1s,
			                                   .terminal_id     = 1,
			                                   .client_entry_id = "00000000-0000-4000-8000-" +
			                                                      std::string(12 - n.size(), '0') + n,
			                                   .source = attendance::entry_source::terminal})
			  .id;
		}

		// Sam: Mon 16 Nov 15:00–18:25; Tue 17 Nov an entry set aside; Wed 18
		// Nov 15:00 and no departure.
		void seed()
		{
			press(sam, local(2026y / November / 16, 15h));
			press(sam, local(2026y / November / 16, 18h, 25min));
			set_aside = press(sam, local(2026y / November / 17, 15h));
			press(sam, local(2026y / November / 18, 15h));
			grant(root);
			REQUIRE(store.void_entry(root, set_aside, "Pressed for a friend"));
			grant(root, false);
		}

		std::unique_ptr<Wt::WWidget> open(const std::string& path)
		{
			auto ctx       = fixture.context();
			ctx.attendance = &store;
			return attendance::make_student_record_view(ctx, attendance::parse_route(path), [this] { return now; });
		}

		std::unique_ptr<Wt::WWidget> open_sam()
		{
			auto widget = open("/attendance/student/" + std::to_string(sam));
			REQUIRE(widget != nullptr);
			return widget;
		}

		long long entries() const { return count_rows(fixture.db_path, "select count(*) from attendance_entry"); }
		long long voids() const { return count_rows(fixture.db_path, "select count(*) from attendance_void"); }
		long long logs() const
		{
			return count_rows(fixture.db_path, "select count(*) from attendance_correction_log");
		}
	};

	std::string html_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const found = find_by_id<Wt::WWidget>(root, id);
		REQUIRE(found != nullptr);
		return render(*found);
	}

	bool has(Wt::WWidget& root, const std::string& id) { return find_by_id<Wt::WWidget>(root, id) != nullptr; }

	// A disclosure's markup, from its <details> (ui::add_disclosure puts the
	// id on the element around it). Empty when there is none.
	std::string details_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const found = find_by_id<Wt::WWidget>(root, id);
		if(found == nullptr)
		{
			return {};
		}
		const auto html  = render(*found);
		const auto start = html.find("<details");
		REQUIRE(start != std::string::npos);
		return html.substr(start);
	}

	// set_team_zone_name is process-wide: unsets it for one scope and puts
	// America/Chicago back however the scope ends, a failed REQUIRE or a
	// throw included, so a failure here cannot leak into later cases.
	struct zone_unset_in_scope
	{
		zone_unset_in_scope() { attendance::set_team_zone_name(""); }
		~zone_unset_in_scope() { attendance::set_team_zone_name("America/Chicago"); }
		zone_unset_in_scope(const zone_unset_in_scope&)            = delete;
		zone_unset_in_scope& operator=(const zone_unset_in_scope&) = delete;
	};
} // namespace
