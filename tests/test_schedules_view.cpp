#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WAnchor.h>
#include <Wt/WLineEdit.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <functional>
#include <optional>
#include <stdexcept>
#include <string>
#include <tuple>

#include "admin_test_fixture.hpp"
#include "attendance_record_fixture.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/lettering.hpp"
#include "attendance/lettering_card.hpp"
#include "attendance/schedule_db.hpp"
#include "attendance/schedule_page.hpp"
#include "attendance/schedules_view.hpp"
#include "attendance/team_clock.hpp"
#include "auth/role.hpp"
#include "toast_capture.hpp"
#include "widgets/confirm_popup.hpp"

// The schedules screens (attendance/schedules_view.cpp, spec
// 2026-12-17-attendance-lettering-design.md, "The screens"): the list, New
// schedule in its popup and on its page, the press re-checks, and the
// sentence every schedules screen shows instead while the team's zone is
// unset.

namespace
{
	struct schedules_fixture
	{
		record_fixture                       r;
		attendance::schedule_db              schedules{r.store, attendance::people_from(r.fixture.users)};
		std::optional<admin::carried_notice> carried;
		// What render_context::navigate was last asked to go to.
		std::optional<std::string> navigated;

		std::unique_ptr<Wt::WWidget> open(const std::string& path)
		{
			auto ctx         = r.fixture.context();
			ctx.attendance   = &r.store;
			ctx.carry_notice = [this](admin::carried_notice notice) { carried = std::move(notice); };
			// As northtown_app::navigate_now, recording where it went.
			ctx.navigate = [this](const std::string& path) {
				navigated       = path;
				auto* const app = Wt::WApplication::instance();
				app->setInternalPath(path, false);
				app->internalPathChanged().emit(app->internalPath());
			};
			return attendance::make_schedules_view(ctx, attendance::parse_route(path), [this] { return r.now; });
		}

		std::unique_ptr<Wt::WWidget> open_list()
		{
			auto widget = open("/attendance/schedules");
			REQUIRE(widget != nullptr);
			return widget;
		}

		std::string value_of(Wt::WWidget& root, const std::string& id)
		{
			auto* const field = find_by_id<Wt::WLineEdit>(root, id);
			REQUIRE(field != nullptr);
			return field->valueText().toUTF8();
		}
	};

	// The <tr> whose first cell links to the schedule, as rendered.
	std::string row_of(Wt::WWidget& root, long long id)
	{
		const auto html = render(root);
		const auto link = html.find(R"(id="attendance-schedule-link-)" + std::to_string(id) + '"');
		REQUIRE(link != std::string::npos);
		const auto start = html.rfind("<tr", link);
		const auto end   = html.find("</tr>", link);
		REQUIRE(start != std::string::npos);
		REQUIRE(end != std::string::npos);
		return html.substr(start, end - start);
	}

	// The cells of a row, as their text, tags dropped.
	std::vector<std::string> cells_of(const std::string& row)
	{
		std::vector<std::string> out;
		std::size_t              at = 0;
		while((at = row.find("<t", at)) != std::string::npos)
		{
			const auto tag = row.substr(at, 3);
			if(tag != "<td" && tag != "<th")
			{
				++at;
				continue;
			}
			const auto  close = row.find(tag == "<td" ? "</td>" : "</th>", at);
			std::string text;
			bool        in_tag = false;
			for(const char c: row.substr(at, close - at))
			{
				if(c == '<')
				{
					in_tag = true;
				}
				else if(c == '>')
				{
					in_tag = false;
				}
				else if(!in_tag)
				{
					text += c;
				}
			}
			out.push_back(text);
			at = close;
		}
		return out;
	}

	// A press with scripts stays on the tab it was made on: nothing
	// navigates, and that tab's section is drawn while the other's is not.
	void check_still_on(Wt::WWidget& root, const std::optional<std::string>& navigated, bool dates)
	{
		CHECK_FALSE(navigated.has_value());
		const auto html = render(root);
		CHECK((html.find(R"(id="attendance-meetings")") != std::string::npos) == dates);
		CHECK((html.find(R"(id="attendance-students")") != std::string::npos) == !dates);
	}

	std::string attribute_of(Wt::WWidget& root, const std::string& id, const std::string& attribute)
	{
		const auto html = render(root);
		const auto at   = html.find(R"(id=")" + id + '"');
		REQUIRE(at != std::string::npos);
		const auto start = html.rfind('<', at);
		const auto tag   = html.substr(start, html.find('>', at) - start);
		const auto key   = tag.find(' ' + attribute + "=\"");
		if(key == std::string::npos)
		{
			return {};
		}
		const auto value = key + attribute.size() + 3;
		return tag.substr(value, tag.find('"', value) - value);
	}
} // namespace

TEST_CASE("the list names each schedule with its span, students and how many are at risk", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	// Sam: Nov 16 15:00–18:25, Nov 17's entry set aside, Nov 18 no departure.
	f.r.seed();
	// Ria: both ended meetings whole.
	f.r.press(f.r.ria, local(2026y / November / 16, 15h));
	f.r.press(f.r.ria, local(2026y / November / 16, 18h));
	f.r.press(f.r.ria, local(2026y / November / 17, 15h));
	f.r.press(f.r.ria, local(2026y / November / 17, 18h));

	const auto build = *f.schedules.create("Build season", "80");
	const auto camp  = *f.schedules.create("Camp", "80");
	for(const auto day: {2026y / November / 16, 2026y / November / 17, 2027y / January / 4})
	{
		REQUIRE(f.schedules.add_meeting(build, attendance::meeting{.day = day, .start = 15h, .end = 18h}));
	}
	// Sam: 3 h of 6 so far, 3 h to come: can't reach 80%. Ria: 6 of 6, on track.
	REQUIRE(f.schedules.assign(build, {f.r.sam, f.r.ria}, 2026y / November / 1) == 2);

	auto       widget = f.open_list();
	const auto html   = render(*widget);
	CHECK(html.find("Lettering schedules") != std::string::npos);
	CHECK(text_of(*widget, "attendance-schedules-heading") == "Schedules");

	const auto built = cells_of(row_of(*widget, build));
	REQUIRE(built.size() == 5);
	CHECK(built[0] == "Build season");
	CHECK(built[1] == "Nov 16, 2026");
	CHECK(built[2] == "Jan 4, 2027");
	CHECK(built[3] == "2");
	CHECK(built[4] == "1");

	const auto empty = cells_of(row_of(*widget, camp));
	REQUIRE(empty.size() == 5);
	CHECK(empty[0] == "Camp");
	CHECK(empty[1] == "None yet");
	CHECK(empty[2] == "None yet");
	CHECK(empty[3] == "0");
	CHECK(empty[4] == "0");

	// Each name links to its schedule's page.
	CHECK(row_of(*widget, build).find("attendance/schedules/" + std::to_string(build) + '"') != std::string::npos);
	CHECK(html.find(R"(id="attendance-schedules-empty")") == std::string::npos);
	CHECK(html.find(R"(id="attendance-schedule-new-open")") != std::string::npos);
	// The list has no tabs of its own, so Schedules is the page.
	CHECK(attribute_of(*widget, "attendance-tab-schedules", "aria-current") == "page");
}

TEST_CASE("the list's Behind column counts Not met once a schedule has ended", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	// Sam: Nov 16 15:00–18:25, Nov 17's entry set aside, Nov 18 no departure.
	f.r.seed();
	const auto ended = *f.schedules.create("Fall camp", "80");
	for(const auto day: {2026y / November / 16, 2026y / November / 17})
	{
		REQUIRE(f.schedules.add_meeting(ended, attendance::meeting{.day = day, .start = 15h, .end = 18h}));
	}
	// Sam: 3 h of 6, and nothing left: Not met.
	REQUIRE(f.schedules.assign(ended, {f.r.sam}, 2026y / November / 1) == 1);

	auto       widget = f.open_list();
	const auto html   = render(*widget);
	CHECK(html.find(">Behind<") != std::string::npos);
	CHECK(html.find("Close or can") == std::string::npos);
	const auto row = cells_of(row_of(*widget, ended));
	REQUIRE(row.size() == 5);
	CHECK(row[4] == "1");
}

TEST_CASE("Behind counts Close, Can't reach and Not met", "[schedules_view]")
{
	using attendance::standing;
	// One of each standing, as a list row's students would be: Behind is 3.
	int behind = 0;
	for(const auto s: {standing::close, standing::cant_reach, standing::not_met, standing::on_track, standing::met,
	                   standing::no_meetings})
	{
		behind += attendance::is_behind(s) ? 1 : 0;
	}
	CHECK(behind == 3);
	CHECK(attendance::is_behind(standing::close));
	CHECK(attendance::is_behind(standing::cant_reach));
	CHECK(attendance::is_behind(standing::not_met));
	CHECK_FALSE(attendance::is_behind(standing::on_track));
	CHECK_FALSE(attendance::is_behind(standing::met));
	CHECK_FALSE(attendance::is_behind(standing::no_meetings));
}

TEST_CASE("with none, the list says so", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	auto                       widget = f.open_list();
	const auto                 html   = render(*widget);
	CHECK(html.find(R"(id="attendance-schedules-empty")") != std::string::npos);
	CHECK(text_of(*widget, "attendance-schedules-empty") ==
	      "There are no schedules yet. A schedule holds the meetings students are expected at and who is measured "
	      "against them.");
	CHECK(html.find("<table") == std::string::npos);
	CHECK(html.find(R"(id="attendance-schedule-new-open")") != std::string::npos);
}

TEST_CASE("New schedule creates it and goes to its page", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	auto                       widget = f.open_list();

	click(*widget, "attendance-schedule-new-open");
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog");
	REQUIRE(dialog != nullptr);
	REQUIRE(dialog->is_open());
	const auto form = render(*dialog);
	CHECK(form.find(R"(for="attendance-schedule-name")") != std::string::npos);
	CHECK(form.find("Attendance required (% of scheduled time)") != std::string::npos);
	CHECK(form.find("needed to letter") == std::string::npos);
	CHECK(attribute_of(*widget, "attendance-schedule-threshold", "type") == "number");
	CHECK(attribute_of(*widget, "attendance-schedule-threshold", "min") == "1");
	CHECK(attribute_of(*widget, "attendance-schedule-threshold", "max") == "100");
	CHECK(attribute_of(*widget, "attendance-schedule-threshold", "step") == "1");
	CHECK(f.value_of(*widget, "attendance-schedule-threshold") == "80");
	CHECK(form.find(R"(id="attendance-schedule-cancel")") < form.find(R"(id="attendance-schedule-create")"));
	CHECK(form.find(R"(data-dialog-action="request-close")") != std::string::npos);

	type_into(*widget, "attendance-schedule-name", "  Build   season ");
	click(*widget, "attendance-schedule-create");

	const auto all = f.schedules.schedules();
	REQUIRE(all.size() == 1);
	CHECK(all[0].schedule.name == "Build season");
	CHECK(all[0].schedule.threshold == 80);
	CHECK(app.internalPath() == attendance::schedule_path(all[0].schedule.id));
	// Through the application's own navigation, not a copy of it.
	CHECK(f.navigated == attendance::schedule_path(all[0].schedule.id));
	CHECK_FALSE(dialog->is_open());
	// The page it lands on says it, and focuses its heading.
	REQUIRE(f.carried.has_value());
	CHECK(f.carried->text == "Created “Build season”.");
	CHECK(f.carried->focus_id == "attendance-schedule-heading");
}

TEST_CASE("a schedule's page leads with its name and says what was carried to it", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = *f.schedules.create("Build season", "80");
	auto                       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "attendance-schedule-heading") == "Build season");
	CHECK(f.open(attendance::schedule_path(id + 1)) == nullptr);
}

TEST_CASE("a taken name is refused on the field, keeping the typing", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	REQUIRE(f.schedules.create("Build season", "80"));
	auto widget = f.open_list();

	click(*widget, "attendance-schedule-new-open");
	type_into(*widget, "attendance-schedule-name", "BUILD season");
	type_into(*widget, "attendance-schedule-threshold", "70");
	click(*widget, "attendance-schedule-create");

	CHECK(f.schedules.schedules().size() == 1);
	CHECK(text_of(*widget, "attendance-schedule-name-error") == "Another schedule already has that name.");
	CHECK(text_of(*widget, "attendance-schedule-dialog-summary") == "Another schedule already has that name.");
	const auto field = render(*find_by_id<Wt::WWidget>(*widget, "attendance-schedule-name"));
	CHECK(field.find(R"(aria-invalid="true")") != std::string::npos);
	CHECK(f.value_of(*widget, "attendance-schedule-name") == "BUILD season");
	CHECK(f.value_of(*widget, "attendance-schedule-threshold") == "70");
	CHECK(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());

	// A threshold refusal goes on its own field, and the name's is cleared.
	type_into(*widget, "attendance-schedule-name", "Camp");
	type_into(*widget, "attendance-schedule-threshold", "120");
	click(*widget, "attendance-schedule-create");
	CHECK(f.schedules.schedules().size() == 1);
	CHECK(text_of(*widget, "attendance-schedule-threshold-error") == "Enter a whole percentage from 1 to 100.");
	CHECK(text_of(*widget, "attendance-schedule-name-error").empty());
}

TEST_CASE("a press after view_attendance went is refused", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	auto                       widget = f.open_list();

	click(*widget, "attendance-schedule-new-open");
	type_into(*widget, "attendance-schedule-name", "Build season");
	REQUIRE(f.r.fixture.users.change_role(f.r.coach, auth::role::student, auth::actor::user(f.r.root)) ==
	        auth::admin_error::none);
	click(*widget, "attendance-schedule-create");

	CHECK(f.schedules.schedules().empty());
	CHECK(text_of(*widget, "attendance-schedules-summary") == "You can no longer manage schedules.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());
	// Redrawn without the control that writes.
	CHECK(render(*widget).find(R"(id="attendance-schedule-new-open")") == std::string::npos);
	CHECK(app.internalPath() != attendance::new_schedule_path);
}

TEST_CASE("without scripts New schedule is its own page", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;

	// The list's "+ New schedule" is a link to the page.
	{
		auto       list = f.open_list();
		const auto html = render(*list);
		const auto at   = html.find(R"(id="attendance-schedule-new-open")");
		REQUIRE(at != std::string::npos);
		const auto tag = html.substr(html.rfind('<', at), html.find('>', at) - html.rfind('<', at));
		CHECK(tag.rfind("<a", 0) == 0);
		CHECK(tag.find("attendance/schedules/new") != std::string::npos);
	}

	auto widget = f.open(std::string{attendance::new_schedule_path});
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find(R"(id="attendance-schedule-name")") != std::string::npos);
	// Cancel is a link back to the list.
	const auto cancel_at = html.find(R"(id="attendance-schedule-cancel")");
	REQUIRE(cancel_at != std::string::npos);
	CHECK(html.substr(html.rfind('<', cancel_at), 2) == "<a");

	type_into(*widget, "attendance-schedule-name", "");
	click(*widget, "attendance-schedule-create");
	CHECK(f.schedules.schedules().empty());
	CHECK(text_of(*widget, "attendance-schedule-name-error") == "Enter a name for the schedule.");
	CHECK(text_of(*widget, "attendance-schedule-summary") == "Enter a name for the schedule.");

	type_into(*widget, "attendance-schedule-name", "Camp");
	type_into(*widget, "attendance-schedule-threshold", "75%");
	click(*widget, "attendance-schedule-create");
	const auto all = f.schedules.schedules();
	REQUIRE(all.size() == 1);
	CHECK(all[0].schedule.threshold == 75);
	CHECK(app.internalPath() == attendance::schedule_path(all[0].schedule.id));
	REQUIRE(f.carried.has_value());
	CHECK(f.carried->text == "Created “Camp”.");
	CHECK(f.carried->focus_id == "attendance-schedule-heading");
}

TEST_CASE("a schedules screen is never built without the navigate hook", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	// go_to's navigation is render_context::navigate: without it every save
	// that moves on would silently stay put, so building such a screen is
	// refused at once rather than at the first press.
	auto ctx       = f.r.fixture.context();
	ctx.attendance = &f.r.store;
	REQUIRE_FALSE(ctx.navigate);
	CHECK_THROWS_AS(attendance::make_schedules_view(ctx, attendance::parse_route("/attendance/schedules"),
	                                                [&f] { return f.r.now; }),
	                std::invalid_argument);
}

TEST_CASE("the screen shows the no-zone sentence while the zone is unset", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	{
		zone_unset_in_scope unset;
		for(const auto& path: {std::string{attendance::schedules_root}, std::string{attendance::new_schedule_path},
		                       attendance::schedule_path(id), attendance::schedule_dates_path(id)})
		{
			INFO(path);
			auto widget = f.open(path);
			REQUIRE(widget != nullptr);
			const auto html = render(*widget);
			CHECK(html.find(R"(id="attendance-no-zone")") != std::string::npos);
			CHECK(html.find("<table") == std::string::npos);
			CHECK(html.find(R"(id="attendance-schedule-new-open")") == std::string::npos);
			CHECK(html.find(R"(id="attendance-schedule-name")") == std::string::npos);
			CHECK(html.find(R"(id="attendance-schedule-dialog")") == std::string::npos);
		}
		// A schedule that is gone is still the 404.
		CHECK(f.open(attendance::schedule_path(id + 1)) == nullptr);
	}
}

TEST_CASE("a press after the zone was unset writes nothing", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	auto                       widget = f.open_list();
	click(*widget, "attendance-schedule-new-open");
	type_into(*widget, "attendance-schedule-name", "Build season");
	{
		zone_unset_in_scope unset;
		click(*widget, "attendance-schedule-create");
		CHECK(f.schedules.schedules().empty());
		CHECK(text_of(*widget, "attendance-schedules-summary") ==
		      "Schedules cannot be changed until the team's time zone is set.");
		const auto html = render(*widget);
		CHECK(html.find(R"(id="attendance-no-zone")") != std::string::npos);
		CHECK(html.find(R"(id="attendance-schedule-new-open")") == std::string::npos);
	}
}

namespace
{
	// Present from `from` to `to` on `day` (a paired visit).
	void attend(record_fixture& r, long long who, year_month_day day, minutes from, minutes to)
	{
		r.press(who, local(day, 0h, from));
		r.press(who, local(day, 0h, to));
	}

	long long student(record_fixture& r, const std::string& username, const std::string& name)
	{
		return r.fixture.users.create_user(username, name, auth::role::student, auth::actor::user(r.root))->user_id;
	}

	// The position of each row id in the rendered page, as listed.
	std::size_t row_at(const std::string& html, long long uid)
	{
		const auto at = html.find(R"(id="attendance-at-risk-)" + std::to_string(uid) + '"');
		REQUIRE(at != std::string::npos);
		return at;
	}

	std::string at_risk_row(const std::string& html, long long uid)
	{
		const auto at    = row_at(html, uid);
		const auto start = html.rfind("<tr", at);
		const auto end   = html.find("</tr>", at);
		return html.substr(start, end - start);
	}

	// The first widget of type T under `root`, depth first.
	template<class T>
	T* find_of_type(Wt::WWidget& root)
	{
		if(auto* const found = dynamic_cast<T*>(&root))
		{
			return found;
		}
		for(auto* const child: root.children())
		{
			if(auto* const found = find_of_type<T>(*child))
			{
				return found;
			}
		}
		return nullptr;
	}

	attendance::schedule_page& page_of(Wt::WWidget& widget)
	{
		auto* const page = dynamic_cast<attendance::schedule_page*>(&widget);
		REQUIRE(page != nullptr);
		return *page;
	}
} // namespace

TEST_CASE("the at-risk table puts the furthest behind first", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 amy = student(f.r, "amy", "Amy");
	const auto                 bo  = student(f.r, "bo", "Bo");
	// Five ended meetings (Nov 16–20, 3 h each) and one to come (Nov 30).
	const auto id = *f.schedules.create("Build season", "80");
	for(const auto day: {2026y / November / 16, 2026y / November / 17, 2026y / November / 18, 2026y / November / 19,
	                     2026y / November / 20, 2026y / November / 30})
	{
		REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = day, .start = 15h, .end = 18h}));
	}
	const std::vector<year_month_day> ended{2026y / November / 16, 2026y / November / 17, 2026y / November / 18,
	                                        2026y / November / 19, 2026y / November / 20};
	// Amy: all five (Met). Bo: four (On track). Ria: three and 2 h 41 m
	// (Close, needs 91%). Sam: three (Can't reach).
	for(std::size_t i = 0; i < 5; ++i)
	{
		attend(f.r, amy, ended[i], 15h, 18h);
		if(i < 4)
		{
			attend(f.r, bo, ended[i], 15h, 18h);
		}
		if(i < 3)
		{
			attend(f.r, f.r.ria, ended[i], 15h, 18h);
			attend(f.r, f.r.sam, ended[i], 15h, 18h);
		}
	}
	attend(f.r, f.r.ria, ended[3], 15h, 17h + 41min);
	REQUIRE(f.schedules.assign(id, {amy, bo, f.r.ria, f.r.sam}, 2026y / November / 1) == 4);

	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find(R"(id="attendance-at-risk")") != std::string::npos);
	CHECK(text_of(*widget, "attendance-at-risk-heading") == "At risk");
	CHECK(html.find("Every assigned student, the furthest behind first") != std::string::npos);
	CHECK(row_at(html, f.r.sam) < row_at(html, f.r.ria));
	CHECK(row_at(html, f.r.ria) < row_at(html, bo));
	CHECK(row_at(html, bo) < row_at(html, amy));

	const auto close = cells_of(at_risk_row(html, f.r.ria));
	REQUIRE(close.size() == 5);
	CHECK(close[0] == "Ria");
	CHECK(close[4] == "Close — needs 91% of what's left");
	CHECK(at_risk_row(html, f.r.ria).find("lettering-standing-close") != std::string::npos);
	CHECK(at_risk_row(html, f.r.sam).find("attendance/student/" + std::to_string(f.r.sam) + '"') !=
	      std::string::npos);
	// Met's check is drawn before its word, aria-hidden: the word carries it.
	// As plain text the two read apart, "✓ Met".
	CHECK(cells_of(at_risk_row(html, amy))[4] == "✓ Met");
	CHECK(cells_of(at_risk_row(html, f.r.sam))[4] == "Can't reach");
	CHECK(cells_of(at_risk_row(html, bo))[4] == "On track");

	CHECK(text_of(*widget, "attendance-schedule-facts") ==
	      "Needs 80% of scheduled time · Nov 16, 2026 to Nov 30, 2026 · "
	      "6 meetings");
}

TEST_CASE("extra credit after the last meeting reaches the figures", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 amy = student(f.r, "amy", "Amy");
	const auto                 bo  = student(f.r, "bo", "Bo");
	const auto                 id  = *f.schedules.create("Build season", "80");
	for(const auto day: {2026y / November / 16, 2026y / November / 17})
	{
		REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = day, .start = 15h, .end = 18h}));
	}
	// A Saturday window after both meetings; Amy and Bo came only to it.
	const auto saturday = 2026y / November / 21;
	REQUIRE(f.schedules.add_extra_credit(id, attendance::extra_credit{.day = saturday, .start = 10h, .end = 12h}));
	attend(f.r, amy, saturday, 10h, 11h + 20min);
	attend(f.r, bo, saturday, 10h, 11h + 20min);
	REQUIRE(f.schedules.assign(id, {amy}, 2026y / November / 1) == 1);
	// Bo's from date is after the window's: it earns him nothing.
	REQUIRE(f.schedules.assign(id, {bo}, 2026y / November / 22) == 1);
	const auto s = *f.schedules.find(id);

	SECTION("the at-risk rows")
	{
		const auto rows = attendance::risk_rows_for(f.schedules, f.r.store, f.r.fixture.users, s, f.r.now, chicago());
		REQUIRE(rows.size() == 2);
		for(const auto& row: rows)
		{
			INFO(row.name);
			if(row.user_id == amy)
			{
				CHECK(row.f.extra_credited == 80min);
				CHECK(row.f.credited == 80min);
				CHECK(row.f.scheduled_so_far == 6h);
			}
			else
			{
				CHECK(row.user_id == bo);
				CHECK(row.f.extra_credited == 0s);
			}
		}
	}

	SECTION("the cards")
	{
		const auto amy_cards =
		  attendance::cards_for(f.schedules, f.r.store, amy, attendance::card_viewer::coach, f.r.now, chicago(), {});
		REQUIRE(amy_cards.size() == 1);
		CHECK(attendance::figures_of(amy_cards.front().results, amy_cards.front().extras).extra_credited == 80min);
		const auto bo_cards =
		  attendance::cards_for(f.schedules, f.r.store, bo, attendance::card_viewer::coach, f.r.now, chicago(), {});
		REQUIRE(bo_cards.size() == 1);
		CHECK(attendance::figures_of(bo_cards.front().results, bo_cards.front().extras).extra_credited == 0s);
	}
}

TEST_CASE("extra credit before a schedule's first meeting reaches the figures", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 amy = student(f.r, "amy", "Amy");
	const auto                 id  = *f.schedules.create("Build season", "80");
	REQUIRE(
	  f.schedules.add_meeting(id, attendance::meeting{.day = 2026y / November / 20, .start = 15h, .end = 18h}));
	const auto early = 2026y / November / 14;
	REQUIRE(f.schedules.add_extra_credit(id, attendance::extra_credit{.day = early, .start = 10h, .end = 12h}));
	attend(f.r, amy, early, 10h, 11h + 20min);
	REQUIRE(f.schedules.assign(id, {amy}, 2026y / November / 1) == 1);
	const auto rows = attendance::risk_rows_for(f.schedules, f.r.store, f.r.fixture.users, *f.schedules.find(id),
	                                            f.r.now, chicago());
	REQUIRE(rows.size() == 1);
	CHECK(rows.front().f.extra_credited == 80min);
	const auto cards =
	  attendance::cards_for(f.schedules, f.r.store, amy, attendance::card_viewer::coach, f.r.now, chicago(), {});
	REQUIRE(cards.size() == 1);
	CHECK(attendance::figures_of(cards.front().results, cards.front().extras).extra_credited == 80min);
}

TEST_CASE("a schedule of extra credit alone stays No meetings", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 amy   = student(f.r, "amy", "Amy");
	const auto                 id    = *f.schedules.create("Camp", "80");
	const auto                 early = 2026y / November / 14;
	REQUIRE(f.schedules.add_extra_credit(id, attendance::extra_credit{.day = early, .start = 10h, .end = 12h}));
	attend(f.r, amy, early, 10h, 11h + 20min);
	REQUIRE(f.schedules.assign(id, {amy}, 2026y / November / 1) == 1);
	const auto rows = attendance::risk_rows_for(f.schedules, f.r.store, f.r.fixture.users, *f.schedules.find(id),
	                                            f.r.now, chicago());
	REQUIRE(rows.size() == 1);
	CHECK(rows.front().f.extra_credited == 80min);
	CHECK(rows.front().s == attendance::standing::no_meetings);
}

TEST_CASE("with nobody assigned, the at-risk table says so", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = *f.schedules.create("Camp", "75");
	auto                       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "attendance-at-risk-empty") == "No students are assigned yet.");
	CHECK(text_of(*widget, "attendance-schedule-facts") == "Needs 75% of scheduled time · No meetings yet");
	CHECK(render(*widget).find("<table") == std::string::npos);
}

TEST_CASE("Edit changes the name and threshold, and the figures follow", "[schedules_view]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	// Three ended meetings and one to come; Ria 6 h 53 m of 9 h so far.
	const auto id = *f.schedules.create("Build season", "80");
	for(const auto day: {2026y / November / 16, 2026y / November / 17, 2026y / November / 18, 2026y / November / 30})
	{
		REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = day, .start = 15h, .end = 18h}));
	}
	attend(f.r, f.r.ria, 2026y / November / 16, 15h, 18h);
	attend(f.r, f.r.ria, 2026y / November / 17, 15h, 18h);
	attend(f.r, f.r.ria, 2026y / November / 18, 15h, 15h + 53min);
	REQUIRE(f.schedules.assign(id, {f.r.ria}, 2026y / November / 1) == 1);

	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	CHECK(cells_of(at_risk_row(render(*widget), f.r.ria))[4] == "Close — needs 91% of what's left");

	page_of(*widget).open_edit_for_test();
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog");
	REQUIRE(dialog != nullptr);
	REQUIRE(dialog->is_open());
	CHECK(f.value_of(*widget, "attendance-schedule-name") == "Build season");
	CHECK(f.value_of(*widget, "attendance-schedule-threshold") == "80");
	type_into(*widget, "attendance-schedule-name", "Season");
	type_into(*widget, "attendance-schedule-threshold", "60");
	click(*widget, "attendance-schedule-save");

	CHECK_FALSE(dialog->is_open());
	const auto saved = f.schedules.find(id);
	REQUIRE(saved.has_value());
	CHECK(saved->name == "Season");
	CHECK(saved->threshold == 60);
	CHECK(toasts.said() == "Saved.");
	CHECK(text_of(*widget, "attendance-schedule-heading") == "Season");
	CHECK(cells_of(at_risk_row(render(*widget), f.r.ria))[4] == "On track");

	// A refusal stays in the popup, on its field.
	page_of(*widget).open_edit_for_test();
	type_into(*widget, "attendance-schedule-threshold", "0");
	click(*widget, "attendance-schedule-save");
	CHECK(dialog->is_open());
	CHECK(text_of(*widget, "attendance-schedule-threshold-error") == "Enter a whole percentage from 1 to 100.");
	CHECK(f.schedules.find(id)->threshold == 60);
}

TEST_CASE("a schedule's page is two tabs, Students and Dates", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h}));

	const auto check_tabs = [&](Wt::WWidget& root, const std::string& current, const std::string& other) {
		const auto html = render(root);
		const auto nav  = html.find(R"(aria-label="Schedule views")");
		REQUIRE(nav != std::string::npos);
		// The heading, the facts, Edit and Delete stay above the tabs.
		for(const std::string above: {"attendance-schedule-heading", "attendance-schedule-facts",
		                              "attendance-schedule-edit-open", "attendance-schedule-delete-open"})
		{
			INFO(above);
			const auto at = html.find(R"(id=")" + above + '"');
			REQUIRE(at != std::string::npos);
			CHECK(at < nav);
		}
		auto* const students = find_by_id<Wt::WAnchor>(root, "attendance-schedule-tab-students");
		auto* const dates    = find_by_id<Wt::WAnchor>(root, "attendance-schedule-tab-dates");
		REQUIRE(students != nullptr);
		REQUIRE(dates != nullptr);
		CHECK(students->link().type() == Wt::LinkType::Url);
		CHECK(students->attributeValue("data-in-session").toUTF8() == attendance::schedule_path(id));
		CHECK(dates->attributeValue("data-in-session").toUTF8() == attendance::schedule_dates_path(id));
		CHECK(students->text().toUTF8() == "Students");
		CHECK(dates->text().toUTF8() == "Dates");
		CHECK(attribute_of(root, "attendance-schedule-tab-" + current, "aria-current") == "page");
		CHECK(attribute_of(root, "attendance-schedule-tab-" + other, "aria-current").empty());
		// The attendance frame's own tabs are still there, Schedules the
		// current section ("true") while the schedule's own tab is the page,
		// as the admin bar's Content tab and its sub-tabs are.
		CHECK(attribute_of(root, "attendance-tab-schedules", "aria-current") == "true");
	};

	{
		auto widget = f.open(attendance::schedule_path(id));
		REQUIRE(widget != nullptr);
		check_tabs(*widget, "students", "dates");
		const auto html = render(*widget);
		const auto risk = html.find(R"(id="attendance-at-risk")");
		const auto list = html.find(R"(id="attendance-students")");
		REQUIRE(risk != std::string::npos);
		REQUIRE(list != std::string::npos);
		CHECK(risk < list);
		CHECK(html.find(R"(id="attendance-meetings")") == std::string::npos);
	}
	{
		auto widget = f.open(attendance::schedule_dates_path(id));
		REQUIRE(widget != nullptr);
		check_tabs(*widget, "dates", "students");
		const auto html = render(*widget);
		CHECK(html.find(R"(id="attendance-meetings")") != std::string::npos);
		CHECK(html.find(R"(id="attendance-at-risk")") == std::string::npos);
		CHECK(html.find(R"(id="attendance-students")") == std::string::npos);
	}
}

TEST_CASE("Edit name and threshold returns to the tab it was opened on", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	for(const auto& [path, shown, hidden]:
	    {std::tuple{attendance::schedule_dates_path(id), "attendance-meetings", "attendance-students"},
	     std::tuple{attendance::schedule_path(id), "attendance-students", "attendance-meetings"}})
	{
		INFO(path);
		f.navigated.reset();
		auto widget = f.open(path);
		REQUIRE(widget != nullptr);
		page_of(*widget).open_edit_for_test();
		type_into(*widget, "attendance-schedule-threshold", "70");
		click(*widget, "attendance-schedule-save");
		CHECK_FALSE(f.navigated.has_value());
		CHECK(find_by_id<Wt::WWidget>(*widget, shown) != nullptr);
		CHECK(find_by_id<Wt::WWidget>(*widget, hidden) == nullptr);
	}
	CHECK(f.schedules.find(id)->threshold == 70);
}

TEST_CASE("Delete schedule asks first in the spec's words", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	REQUIRE(
	  f.schedules.add_meeting(id, attendance::meeting{.day = 2026y / November / 16, .start = 15h, .end = 18h}));
	REQUIRE(f.schedules.assign(id, {f.r.ria}, 2026y / November / 1) == 1);

	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	auto* const confirm = find_of_type<ui::confirm_popup>(*widget);
	REQUIRE(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-confirm") != nullptr);
	REQUIRE(confirm != nullptr);

	page_of(*widget).delete_for_test();
	CHECK(confirm->is_asking("attendance-schedule-delete"));
	CHECK(text_of(*widget, "attendance-schedule-delete-explanation") ==
	      "Its meetings and assignments are removed. Attendance entries are not touched.");
	CHECK(render(*confirm).find("Delete Build season?") != std::string::npos);
	click(*widget, "attendance-schedule-delete-safe");
	CHECK_FALSE(confirm->is_open());
	CHECK(f.schedules.find(id).has_value());

	page_of(*widget).delete_for_test();
	page_of(*widget).confirm_for_test();
	CHECK_FALSE(f.schedules.find(id).has_value());
	CHECK(f.schedules.meetings_of(id).empty());
	CHECK(f.schedules.assignments_of(id).empty());
	CHECK(app.internalPath() == attendance::schedules_root);
	REQUIRE(f.carried.has_value());
	CHECK(f.carried->text == "Deleted “Build season”.");
	CHECK(f.carried->focus_id == "attendance-schedules-heading");
}

TEST_CASE("without scripts the delete question is in place, safe first", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	const auto        id     = *f.schedules.create("Build season", "80");
	auto              widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);

	// Edit is a link to its page.
	{
		const auto html = render(*widget);
		const auto at   = html.find(R"(id="attendance-schedule-edit-open")");
		REQUIRE(at != std::string::npos);
		const auto tag = html.substr(html.rfind('<', at), html.find('>', at) - html.rfind('<', at));
		CHECK(tag.rfind("<a", 0) == 0);
		CHECK(tag.find(attendance::schedule_edit_path(id).substr(1) + '"') != std::string::npos);
	}

	page_of(*widget).delete_for_test();
	const auto html   = render(*widget);
	const auto safe   = html.find(R"(id="attendance-schedule-delete-safe")");
	const auto action = html.find(R"(id="attendance-schedule-delete-action")");
	REQUIRE(safe != std::string::npos);
	REQUIRE(action != std::string::npos);
	CHECK(safe < action);
	CHECK(html.substr(html.rfind('<', safe), html.find('>', safe) - html.rfind('<', safe)).find("autofocus") !=
	      std::string::npos);
	CHECK(html.find("Its meetings and assignments are removed. Attendance entries are not touched.") !=
	      std::string::npos);

	click(*widget, "attendance-schedule-delete-action");
	CHECK_FALSE(f.schedules.find(id).has_value());
	CHECK(app.internalPath() == attendance::schedules_root);
	REQUIRE(f.carried.has_value());
	CHECK(f.carried->text == "Deleted “Build season”.");
}

TEST_CASE("without scripts Edit is its own page", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	const auto        id     = *f.schedules.create("Build season", "80");
	auto              widget = f.open(attendance::schedule_edit_path(id));
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "attendance-schedule-heading") == "Build season");
	CHECK(f.value_of(*widget, "attendance-schedule-name") == "Build season");
	// The edit page draws no Students / Dates tabs, so Schedules is the page.
	CHECK(attribute_of(*widget, "attendance-tab-schedules", "aria-current") == "page");
	type_into(*widget, "attendance-schedule-threshold", "70%");
	click(*widget, "attendance-schedule-save");
	CHECK(f.schedules.find(id)->threshold == 70);
	CHECK(app.internalPath() == attendance::schedule_path(id));
	REQUIRE(f.carried.has_value());
	CHECK(f.carried->text == "Saved.");
	CHECK(f.carried->focus_id == "attendance-schedule-heading");
}

TEST_CASE("a schedule deleted in another tab answers the next press", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = *f.schedules.create("Build season", "80");
	auto                       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	page_of(*widget).open_edit_for_test();
	REQUIRE(f.schedules.remove(id));
	click(*widget, "attendance-schedule-save");
	CHECK(page_of(*widget).summary_text() == "That schedule no longer exists.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());
	// Redrawn without anything that writes.
	const auto html = render(*widget);
	CHECK(html.find(R"(id="attendance-schedule-edit-open")") == std::string::npos);
	CHECK(html.find(R"(id="attendance-schedule-delete-open")") == std::string::npos);
}

TEST_CASE("an unknown schedule id is the 404", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	CHECK(f.open(attendance::schedule_path(id + 1)) == nullptr);
	CHECK(f.open(attendance::schedule_edit_path(id + 1)) == nullptr);
	CHECK(f.open(attendance::schedule_edit_path(id)) != nullptr);
}

namespace
{
	// Asks Delete schedule, lets `meanwhile` change the world, answers Delete
	// schedule, and answers the DOM id the closing question sent the focus
	// to (read as the question closes, before the dialog spends it).
	std::string focus_after_failed_delete(schedules_fixture& f, Wt::WWidget& widget,
	                                      const std::function<void()>& meanwhile)
	{
		auto* const confirm = find_of_type<ui::confirm_popup>(widget);
		auto* const dialog  = find_by_id<ui::modal_dialog>(widget, "attendance-schedule-confirm");
		REQUIRE(confirm != nullptr);
		REQUIRE(dialog != nullptr);
		std::string focus;
		dialog->closed().connect([&focus, dialog] { focus = dialog->focus_after_for_test(); });
		page_of(widget).delete_for_test();
		REQUIRE(confirm->is_asking("attendance-schedule-delete"));
		meanwhile();
		page_of(widget).confirm_for_test();
		CHECK_FALSE(confirm->is_open());
		(void)f;
		return focus;
	}
} // namespace

TEST_CASE("a delete refused under the question puts the focus on the summary", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;

	SECTION("deleted in another tab")
	{
		const auto id     = *f.schedules.create("Build season", "80");
		auto       widget = f.open(attendance::schedule_path(id));
		REQUIRE(widget != nullptr);
		const auto focus = focus_after_failed_delete(f, *widget, [&] { REQUIRE(f.schedules.remove(id)); });
		CHECK(page_of(*widget).summary_text() == "That schedule no longer exists.");
		CHECK(focus == "attendance-schedule-summary");
		CHECK(app.internalPath() != attendance::schedules_root);
	}
	SECTION("view_attendance gone")
	{
		const auto id     = *f.schedules.create("Build season", "80");
		auto       widget = f.open(attendance::schedule_path(id));
		REQUIRE(widget != nullptr);
		const auto focus = focus_after_failed_delete(f, *widget, [&] {
			REQUIRE(f.r.fixture.users.change_role(f.r.coach, auth::role::student, auth::actor::user(f.r.root)) ==
			        auth::admin_error::none);
		});
		CHECK(page_of(*widget).summary_text() == "You can no longer manage schedules.");
		CHECK(focus == "attendance-schedule-summary");
		CHECK(f.schedules.find(id).has_value());
	}
}

namespace
{
	// Mon, Wed and Sat.
	attendance::weekday_set mon_wed_sat()
	{
		return {std::chrono::Monday, std::chrono::Wednesday, std::chrono::Saturday};
	}
} // namespace

TEST_CASE("the spec's pattern adds 46 meetings after showing the count", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id     = *f.schedules.create("Build season", "80");
	auto                        widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);

	page.open_pattern_for_test();
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog");
	REQUIRE(dialog->is_open());
	{
		const auto form = render(*dialog);
		CHECK(form.find(R"(id="attendance-pattern-days")") != std::string::npos);
		CHECK(form.find("Monday") < form.find("Sunday"));
		CHECK(form.find(R"(id="attendance-pattern-day-mon")") != std::string::npos);
		CHECK(form.find(R"(id="attendance-pattern-day-sun")") != std::string::npos);
		CHECK(attribute_of(*widget, "attendance-pattern-start", "type") == "time");
		CHECK(attribute_of(*widget, "attendance-pattern-first", "type") == "date");
		CHECK(form.find(R"(id="attendance-schedule-cancel")") < form.find(R"(id="attendance-pattern-next")"));
	}
	page.fill_pattern_for_test(mon_wed_sat(), "15:00", "18:00", "2027-01-04", "2027-04-20");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-pattern-count") ==
	      "This adds 46 meetings, from Jan 4, 2027 to Apr 19, 2027.");
	CHECK(f.schedules.meetings_of(id).empty());
	{
		const auto form = render(*dialog);
		CHECK(form.find(R"(id="attendance-pattern-back")") < form.find(R"(id="attendance-pattern-add")"));
		CHECK(form.find("Add 46 meetings") != std::string::npos);
		CHECK(attribute_of(*widget, "attendance-pattern-start", "readonly") == "readonly");
	}

	page.pattern_add_for_test();
	CHECK(f.schedules.meetings_of(id).size() == 46);
	CHECK(toasts.said() == "Added 46 meetings.");
	CHECK_FALSE(dialog->is_open());
	check_still_on(*widget, f.navigated, true);
	CHECK(text_of(*widget, "attendance-meetings-heading") == "Meetings");
	CHECK(render(*widget).find(R"(id="attendance-meetings-2027-01")") != std::string::npos);

	// The off-season, in the same schedule.
	page.open_pattern_for_test();
	page.fill_pattern_for_test({std::chrono::Tuesday}, "18:00", "20:00", "2027-05-04", "2027-12-14");
	page.pattern_next_for_test();
	page.pattern_add_for_test();
	CHECK(f.schedules.meetings_of(id).size() == 79);
	CHECK(toasts.said() == "Added 33 meetings.");
}

TEST_CASE("a pattern added after another tab's meeting skips it and says so", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id     = *f.schedules.create("Build season", "80");
	auto                        widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);

	page.open_pattern_for_test();
	page.fill_pattern_for_test({std::chrono::Monday, std::chrono::Wednesday}, "15:00", "18:00", "2027-01-04",
	                           "2027-01-13");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-pattern-count") == "This adds 4 meetings, from Jan 4, 2027 to Jan 13, 2027.");
	REQUIRE(f.schedules.add_meeting(
	  id, attendance::meeting{.day = 2027y / January / 6, .start = 15h + 30min, .end = 16h + 30min}));
	page.pattern_add_for_test();
	CHECK(f.schedules.meetings_of(id).size() == 4);
	CHECK(toasts.said() == "Added 3 meetings. 1 was skipped: it overlaps a meeting already in the schedule.");
}

TEST_CASE("the count says which dates a pattern skips", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	for(const auto day: {2027y / January / 6, 2027y / January / 11})
	{
		REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = day, .start = 16h, .end = 17h}));
	}
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	page.open_pattern_for_test();
	page.fill_pattern_for_test({std::chrono::Monday, std::chrono::Wednesday}, "15:00", "18:00", "2027-01-04",
	                           "2027-01-13");
	page.pattern_next_for_test();
	CHECK(
	  text_of(*widget, "attendance-pattern-count") ==
	  "This adds 2 meetings, from Jan 4, 2027 to Jan 13, 2027. 2 dates are skipped: they overlap meetings already "
	  "in the schedule.");
	// Back keeps what was typed, and the fields can be changed again.
	click(*widget, "attendance-pattern-back");
	CHECK(f.value_of(*widget, "attendance-pattern-first") == "2027-01-04");
	CHECK(attribute_of(*widget, "attendance-pattern-first", "readonly").empty());
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-pattern-next") != nullptr);
}

TEST_CASE("a date the clocks skip is counted apart at Next and at Add", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id     = *f.schedules.create("Sundays", "80");
	auto                        widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	// 2027-03-14 in Chicago: 2:00 to 3:00 does not happen.
	page.open_pattern_for_test();
	page.fill_pattern_for_test({std::chrono::Sunday}, "02:10", "02:40", "2027-03-07", "2027-03-21");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-pattern-count") ==
	      "This adds 2 meetings, from Mar 7, 2027 to Mar 21, 2027. 1 date is skipped: its start time does not "
	      "exist that day (the clocks go forward).");
	CHECK(render(*widget).find("Add 2 meetings") != std::string::npos);
	page.pattern_add_for_test();
	CHECK(f.schedules.meetings_of(id).size() == 2);
	CHECK(toasts.said() ==
	      "Added 2 meetings. 1 date was skipped: its start time does not exist that day (the clocks go forward).");
}

TEST_CASE("pattern refusals land on their fields", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = *f.schedules.create("Build season", "80");
	auto                       widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	page.open_pattern_for_test();

	page.fill_pattern_for_test({}, "15:00", "18:00", "2027-01-04", "2027-04-20");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-pattern-days-error") == "Choose at least one day of the week.");
	CHECK(text_of(*widget, "attendance-schedule-dialog-summary") == "Choose at least one day of the week.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-pattern-count") == nullptr);

	page.fill_pattern_for_test(mon_wed_sat(), "18:00", "15:00", "2027-01-04", "2027-04-20");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-pattern-days-error").empty());
	CHECK(text_of(*widget, "attendance-pattern-end-error") ==
	      "A meeting must end after it starts, on the same day.");
	CHECK(attribute_of(*widget, "attendance-pattern-end", "aria-invalid") == "true");

	page.fill_pattern_for_test(mon_wed_sat(), "15:00", "18:00", "2027-01-04", "2028-01-05");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-pattern-end-error").empty());
	CHECK(text_of(*widget, "attendance-pattern-last-error") ==
	      "Choose a first and last date within a year of each other.");
	CHECK(attribute_of(*widget, "attendance-pattern-last", "aria-invalid") == "true");
	CHECK(f.value_of(*widget, "attendance-pattern-last") == "2028-01-05");
	CHECK(f.schedules.meetings_of(id).empty());
}

TEST_CASE("one meeting is refused when it overlaps, naming the other", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h}));
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);

	page.open_meeting_new_for_test();
	{
		const auto form = render(*find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog"));
		CHECK(form.find(R"(id="attendance-schedule-cancel")") < form.find(R"(id="attendance-meeting-add")"));
		CHECK(attribute_of(*widget, "attendance-meeting-date", "type") == "date");
		CHECK(attribute_of(*widget, "attendance-meeting-start", "type") == "time");
	}
	page.fill_meeting_for_test("2027-01-04", "17:00", "19:00");
	page.save_meeting_for_test();
	CHECK(text_of(*widget, "attendance-meeting-start-error") ==
	      "This meeting overlaps another meeting on the same day. It runs 3:00 pm – 6:00 pm.");
	CHECK(attribute_of(*widget, "attendance-meeting-start", "aria-invalid") == "true");
	CHECK(f.value_of(*widget, "attendance-meeting-start") == "17:00");
	CHECK(f.schedules.meetings_of(id).size() == 1);

	// Touching is not overlapping.
	page.fill_meeting_for_test("2027-01-04", "18:00", "19:00");
	page.save_meeting_for_test();
	CHECK(f.schedules.meetings_of(id).size() == 2);
	CHECK(toasts.said() == "Added the meeting.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());
}

TEST_CASE("meetings are listed by month with their length", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	{
		auto       widget = f.open(attendance::schedule_dates_path(id));
		const auto html   = render(*widget);
		CHECK(html.find(R"(id="attendance-meetings")") != std::string::npos);
		CHECK(text_of(*widget, "attendance-meetings-empty") == "There are no meetings yet.");
		CHECK(html.find(R"(id="attendance-pattern-open")") < html.find(R"(id="attendance-meeting-new-open")"));
	}
	const auto jan =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h});
	const auto feb = *f.schedules.add_meeting(
	  id, attendance::meeting{.day = 2027y / February / 1, .start = 18h, .end = 19h + 30min});
	auto       widget = f.open(attendance::schedule_dates_path(id));
	const auto html   = render(*widget);
	CHECK(html.find(R"(id="attendance-meetings-2027-01")") != std::string::npos);
	CHECK(text_of(*widget, "attendance-meetings-2027-01") == "January 2027");
	CHECK(text_of(*widget, "attendance-meetings-2027-02") == "February 2027");
	CHECK(html.find("Meetings in January 2027") != std::string::npos);
	const auto row = [&html](long long mid) {
		const auto at = html.find(R"(<tr id="attendance-meeting-)" + std::to_string(mid) + '"');
		REQUIRE(at != std::string::npos);
		return cells_of(html.substr(at, html.find("</tr>", at) - at));
	};
	const auto first = row(jan);
	REQUIRE(first.size() == 3);
	CHECK(first[0] == "Mon, Jan 4 · 3:00 pm – 6:00 pm");
	CHECK(first[1] == "3 h");
	CHECK(row(feb)[1] == "1 h 30 min");
	CHECK(html.find("attendance-meetings-empty") == std::string::npos);
	CHECK(html.find(R"(id="attendance-meeting-)" + std::to_string(feb) + R"(-edit")") != std::string::npos);
	CHECK(html.find("the meeting on Feb 1, 2027") != std::string::npos);
}

TEST_CASE("edit and remove a meeting", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id = *f.schedules.create("Build season", "80");
	const auto                  a =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h});
	const auto b =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 6, .start = 15h, .end = 18h});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);

	page.open_meeting_edit_for_test(a);
	CHECK(f.value_of(*widget, "attendance-meeting-date") == "2027-01-04");
	CHECK(f.value_of(*widget, "attendance-meeting-start") == "15:00");
	CHECK(f.value_of(*widget, "attendance-meeting-end") == "18:00");
	page.fill_meeting_for_test("2027-01-05", "16:00", "18:00");
	page.save_meeting_for_test();
	CHECK(toasts.said() == "Saved.");
	// Still on the Dates tab, which the popup was opened on.
	CHECK_FALSE(f.navigated.has_value());
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-meetings") != nullptr);
	{
		const auto meetings = f.schedules.meetings_of(id);
		REQUIRE(meetings.size() == 2);
		CHECK(meetings[0].id == a);
		CHECK(meetings[0].day == 2027y / January / 5);
		CHECK(meetings[0].start == 16h);
	}

	auto* const confirm = find_of_type<ui::confirm_popup>(*widget);
	auto* const asked   = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-confirm");
	REQUIRE(confirm != nullptr);
	std::string focus;
	asked->closed().connect([&focus, asked] { focus = asked->focus_after_for_test(); });
	page.remove_meeting_for_test(a);
	CHECK(confirm->is_asking("attendance-meeting-remove"));
	CHECK(render(*confirm).find("Remove the meeting on Tue, Jan 5, 2027 · 4:00 pm – 6:00 pm?") != std::string::npos);
	CHECK(text_of(*widget, "attendance-meeting-remove-explanation") ==
	      "Every assigned student's figures are worked out again without it. Attendance entries are not touched.");
	click(*widget, "attendance-meeting-remove-action");
	CHECK(f.schedules.meetings_of(id).size() == 1);
	CHECK(toasts.said() == "Removed the meeting.");
	check_still_on(*widget, f.navigated, true);
	CHECK(focus == "attendance-meeting-" + std::to_string(b) + "-edit");

	// The last in its month sends the focus to the section's heading.
	page.remove_meeting_for_test(b);
	click(*widget, "attendance-meeting-remove-action");
	CHECK(f.schedules.meetings_of(id).empty());
	CHECK(focus == "attendance-meetings-heading");
	CHECK(text_of(*widget, "attendance-meetings-empty") == "There are no meetings yet.");
}

TEST_CASE("a meeting removed in another tab answers the next press", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	const auto                 a =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	page.open_meeting_edit_for_test(a);
	REQUIRE(f.schedules.remove_meeting(id, a));
	page.fill_meeting_for_test("2027-01-05", "16:00", "18:00");
	page.save_meeting_for_test();
	CHECK(page.summary_text() == "That meeting is no longer in the schedule.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());
	CHECK(f.schedules.meetings_of(id).empty());
}

TEST_CASE("without scripts a meeting removed since its page was drawn leaves no form",
          "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	const auto        id = *f.schedules.create("Build season", "80");
	const auto        a =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h});
	auto widget = f.open(attendance::meeting_path(id, a));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	REQUIRE(find_by_id<Wt::WWidget>(*widget, "attendance-meeting-save") != nullptr);
	REQUIRE(f.schedules.remove_meeting(id, a));
	page.fill_meeting_for_test("2027-01-05", "16:00", "18:00");
	page.save_meeting_for_test();
	CHECK(page.summary_text() == "That meeting is no longer in the schedule.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-meeting-save") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-meeting-date") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-schedule-back") != nullptr);
	CHECK(f.schedules.meetings_of(id).empty());
}

TEST_CASE("without scripts the pattern is a page in two steps", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	const auto        id = *f.schedules.create("Build season", "80");
	{
		auto       widget = f.open(attendance::schedule_dates_path(id));
		const auto html   = render(*widget);
		for(const std::string open: {"attendance-pattern-open", "attendance-meeting-new-open"})
		{
			const auto at = html.find(R"(id=")" + open + '"');
			REQUIRE(at != std::string::npos);
			CHECK(html.substr(html.rfind('<', at), 2) == "<a");
		}
		CHECK(html.find(attendance::pattern_path(id).substr(1) + '"') != std::string::npos);
	}

	auto widget = f.open(attendance::pattern_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-pattern-days") != nullptr);
	page.fill_pattern_for_test(mon_wed_sat(), "15:00", "18:00", "2027-01-04", "2027-04-20");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-pattern-count") ==
	      "This adds 46 meetings, from Jan 4, 2027 to Apr 19, 2027.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-pattern-add") != nullptr);
	CHECK(f.schedules.meetings_of(id).empty());
	page.pattern_add_for_test();
	CHECK(f.schedules.meetings_of(id).size() == 46);
	CHECK(app.internalPath() == attendance::schedule_dates_path(id));
	REQUIRE(f.carried.has_value());
	CHECK(f.carried->text == "Added 46 meetings.");
	CHECK(f.carried->focus_id == "attendance-pattern-open");
}

TEST_CASE("without scripts one meeting and its edit are pages, and Remove asks in place",
          "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	const auto        id = *f.schedules.create("Build season", "80");

	{
		auto widget = f.open(attendance::meeting_new_path(id));
		REQUIRE(widget != nullptr);
		auto& page = page_of(*widget);
		page.fill_meeting_for_test("2027-01-04", "15:00", "18:00");
		page.save_meeting_for_test();
		REQUIRE(f.schedules.meetings_of(id).size() == 1);
		CHECK(app.internalPath() == attendance::schedule_dates_path(id));
		REQUIRE(f.carried.has_value());
		CHECK(f.carried->text == "Added the meeting.");
	}
	const auto mid = f.schedules.meetings_of(id).front().id;
	CHECK(f.open(attendance::meeting_path(id, mid + 1)) == nullptr);
	{
		auto widget = f.open(attendance::meeting_path(id, mid));
		REQUIRE(widget != nullptr);
		auto& page = page_of(*widget);
		CHECK(f.value_of(*widget, "attendance-meeting-start") == "15:00");
		page.fill_meeting_for_test("2027-01-04", "16:00", "18:00");
		page.save_meeting_for_test();
		CHECK(f.schedules.meetings_of(id).front().start == 16h);
		CHECK(f.carried->text == "Saved.");
		CHECK(f.carried->focus_id == "attendance-meeting-" + std::to_string(mid) + "-edit");
		CHECK(app.internalPath() == attendance::schedule_dates_path(id));
	}
	{
		auto  widget = f.open(attendance::schedule_dates_path(id));
		auto& page   = page_of(*widget);
		app.setInternalPath(attendance::schedule_dates_path(id), false);
		f.navigated.reset();
		page.remove_meeting_for_test(mid);
		const auto html   = render(*widget);
		const auto safe   = html.find(R"(id="attendance-meeting-remove-safe")");
		const auto action = html.find(R"(id="attendance-meeting-remove-action")");
		REQUIRE(safe != std::string::npos);
		REQUIRE(action != std::string::npos);
		CHECK(safe < action);
		click(*widget, "attendance-meeting-remove-action");
		CHECK(f.schedules.meetings_of(id).empty());
		CHECK(text_of(*widget, "attendance-meetings-empty") == "There are no meetings yet.");
		// Answered in place on the Dates tab's own address.
		CHECK_FALSE(f.navigated.has_value());
		CHECK(app.internalPath() == attendance::schedule_dates_path(id));
	}
}

namespace
{
	long long mentor(record_fixture& r, const std::string& username, const std::string& name)
	{
		return r.fixture.users.create_user(username, name, auth::role::mentor, auth::actor::user(r.root))->user_id;
	}

	// The <tr> of a student in the Students table, as rendered.
	std::string assigned_row(const std::string& html, long long uid)
	{
		const auto at = html.find(R"(id="attendance-assigned-)" + std::to_string(uid) + '"');
		REQUIRE(at != std::string::npos);
		const auto start = html.rfind("<tr", at);
		const auto end   = html.find("</tr>", at);
		return html.substr(start, end - start);
	}
} // namespace

TEST_CASE("assign lists only Students not yet assigned, from today by default", "[schedules_view][students]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 ana = student(f.r, "ana", "Ana");
	const auto                 max = mentor(f.r, "max", "Max");
	const auto                 id  = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.assign(id, {ana, f.r.ria}, 2026y / November / 1) == 2);

	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	{
		const auto html = render(*widget);
		CHECK(html.find(R"(id="attendance-students")") != std::string::npos);
		CHECK(text_of(*widget, "attendance-students-heading") == "Students");
		CHECK(html.find("Students measured against Build season") != std::string::npos);
		const auto ana_row = cells_of(assigned_row(html, ana));
		REQUIRE(ana_row.size() == 3);
		CHECK(ana_row[0] == "Ana");
		CHECK(ana_row[1] == "Nov 1, 2026");
		CHECK(html.find("the from date for Ana") != std::string::npos);
		// By name: Ana before Ria.
		CHECK(html.find(R"(id="attendance-assigned-)" + std::to_string(ana) + '"') <
		      html.find(R"(id="attendance-assigned-)" + std::to_string(f.r.ria) + '"'));
		CHECK(html.find(R"(id="attendance-assign-open")") != std::string::npos);
	}

	page_of(*widget).open_assign_for_test();
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog");
	REQUIRE(dialog != nullptr);
	REQUIRE(dialog->is_open());
	const auto form = render(*dialog);
	CHECK(form.find(R"(id="attendance-assign-list")") != std::string::npos);
	CHECK(form.find("Students not yet assigned") != std::string::npos);
	CHECK(form.find(R"(id="attendance-assign-student-)" + std::to_string(f.r.sam) + '"') != std::string::npos);
	for(const auto other: {ana, f.r.ria, max, f.r.coach, f.r.root})
	{
		CHECK(form.find(R"(id="attendance-assign-student-)" + std::to_string(other) + '"') == std::string::npos);
	}
	CHECK(f.value_of(*widget, "attendance-assign-from") == "2026-11-26");
	CHECK(attribute_of(*widget, "attendance-assign-from", "type") == "date");
	CHECK(text_of(*widget, "attendance-assign-from-hint") ==
	      "Only meetings on or after this date count for the students ticked.");
	CHECK(attribute_of(*widget, "attendance-assign-from", "aria-describedby").find("attendance-assign-from-hint") !=
	      std::string::npos);
	CHECK(form.find(R"(id="attendance-schedule-cancel")") < form.find(R"(id="attendance-assign-save")"));
}

TEST_CASE("assigning ticked students with one from date", "[schedules_view][students]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / February / 3, .start = 15h, .end = 18h}));
	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "attendance-students-empty") == "No students are assigned yet.");
	auto& page = page_of(*widget);

	// None ticked is refused on the list.
	page.open_assign_for_test();
	page.assign_for_test();
	CHECK(text_of(*widget, "attendance-assign-list-error") == "Choose at least one student.");
	CHECK(attribute_of(*widget, "attendance-assign-list", "aria-invalid") == "true");
	CHECK(f.schedules.assignments_of(id).empty());

	// Fixed, and the list is no longer marked, though the from date now is.
	page.tick_student_for_test(f.r.sam, true);
	page.set_from_for_test("not a date");
	page.assign_for_test();
	CHECK(text_of(*widget, "attendance-assign-list-error").empty());
	CHECK(attribute_of(*widget, "attendance-assign-list", "aria-invalid") != "true");

	page.set_from_for_test("2027-02-01");
	page.assign_for_test();
	const auto assigned = f.schedules.assignments_of(id);
	REQUIRE(assigned.size() == 1);
	CHECK(assigned[0] == attendance::assignment{.user_id = f.r.sam, .from = 2027y / February / 1});
	CHECK(toasts.said() == "Assigned 1 student.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());
	check_still_on(*widget, f.navigated, false);
	const auto html = render(*widget);
	CHECK(html.find(R"(id="attendance-at-risk-)" + std::to_string(f.r.sam) + '"') != std::string::npos);
	CHECK(cells_of(assigned_row(html, f.r.sam))[1] == "Feb 1, 2027");

	// Several at once.
	const auto ana = student(f.r, "ana", "Ana");
	page.open_assign_for_test();
	page.tick_student_for_test(ana, true);
	page.tick_student_for_test(f.r.ria, true);
	page.assign_for_test();
	CHECK(toasts.said() == "Assigned 2 students.");
	CHECK(f.schedules.assignments_of(id).size() == 3);

	// Every student assigned: the list says so, and offers only Close.
	page.open_assign_for_test();
	const auto none = render(*find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog"));
	CHECK(text_of(*widget, "attendance-assign-none") == "Every student is already assigned.");
	CHECK(none.find(R"(id="attendance-assign-save")") == std::string::npos);
	CHECK(none.find(R"(id="attendance-assign-from")") == std::string::npos);
	CHECK(none.find(R"(id="attendance-assign-close")") != std::string::npos);
}

TEST_CASE("students assigned meanwhile in another tab are said to be already assigned",
          "[schedules_view][students]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id     = *f.schedules.create("Build season", "80");
	auto                        widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);

	// One ticked, assigned since by another tab.
	page.open_assign_for_test();
	page.tick_student_for_test(f.r.sam, true);
	REQUIRE(f.schedules.assign(id, {f.r.sam}, 2026y / November / 2) == 1);
	page.assign_for_test();
	CHECK(toasts.said() == "Sam Student was already assigned.");
	CHECK(f.schedules.assignments_of(id).size() == 1);

	// Two ticked, both assigned since.
	const auto ana = student(f.r, "ana", "Ana");
	page.open_assign_for_test();
	page.tick_student_for_test(ana, true);
	page.tick_student_for_test(f.r.ria, true);
	REQUIRE(f.schedules.assign(id, {ana, f.r.ria}, 2026y / November / 2) == 2);
	page.assign_for_test();
	CHECK(toasts.said() == "They were already assigned.");
	CHECK(f.schedules.assignments_of(id).size() == 3);
}

TEST_CASE("a student who stopped being one is named and nothing is assigned", "[schedules_view][students]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = *f.schedules.create("Build season", "80");
	auto                       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	page.open_assign_for_test();
	page.tick_student_for_test(f.r.sam, true);
	page.tick_student_for_test(f.r.ria, true);
	REQUIRE(f.r.fixture.users.change_role(f.r.sam, auth::role::mentor, auth::actor::user(f.r.root)) ==
	        auth::admin_error::none);
	page.assign_for_test();
	CHECK(text_of(*widget, "attendance-schedule-dialog-summary") ==
	      "Sam Student is no longer a student. Nothing was assigned.");
	CHECK(f.schedules.assignments_of(id).empty());
	CHECK(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());
}

TEST_CASE("Change moves the from date and the figures follow", "[schedules_view][students]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  id = *f.schedules.create("Build season", "80");
	REQUIRE(
	  f.schedules.add_meeting(id, attendance::meeting{.day = 2026y / November / 16, .start = 15h, .end = 18h}));
	REQUIRE(
	  f.schedules.add_meeting(id, attendance::meeting{.day = 2026y / November / 30, .start = 15h, .end = 18h}));
	attend(f.r, f.r.ria, 2026y / November / 16, 15h, 18h);
	REQUIRE(f.schedules.assign(id, {f.r.ria}, 2026y / November / 1) == 1);

	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	CHECK(cells_of(at_risk_row(render(*widget), f.r.ria))[1] == "100%");

	auto& page = page_of(*widget);
	page.open_change_for_test(f.r.ria);
	auto* const dialog = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog");
	REQUIRE(dialog->is_open());
	CHECK(f.value_of(*widget, "attendance-assigned-from") == "2026-11-01");
	CHECK(attribute_of(*widget, "attendance-assigned-from", "type") == "date");
	{
		const auto form = render(*dialog);
		CHECK(form.find(R"(id="attendance-schedule-cancel")") < form.find(R"(id="attendance-assigned-save")"));
	}
	type_into(*widget, "attendance-assigned-from", "2026-11-17");
	page.save_change_for_test();
	CHECK_FALSE(dialog->is_open());
	CHECK(toasts.said() == "Saved.");
	check_still_on(*widget, f.navigated, false);
	REQUIRE(f.schedules.assignments_of(id).size() == 1);
	CHECK(f.schedules.assignments_of(id)[0].from == 2026y / November / 17);
	const auto html = render(*widget);
	CHECK(cells_of(at_risk_row(html, f.r.ria))[1] == "No meetings yet");
	CHECK(cells_of(assigned_row(html, f.r.ria))[1] == "Nov 17, 2026");

	// A date that does not read stays in the popup, on its field.
	page.open_change_for_test(f.r.ria);
	type_into(*widget, "attendance-assigned-from", "soon");
	page.save_change_for_test();
	CHECK(dialog->is_open());
	CHECK(text_of(*widget, "attendance-assigned-from-error") == "Enter a date.");

	// Removed in another tab: said, and the popup closes.
	REQUIRE(f.schedules.unassign(id, f.r.ria));
	type_into(*widget, "attendance-assigned-from", "2026-11-18");
	page.save_change_for_test();
	CHECK_FALSE(dialog->is_open());
	CHECK(page.summary_text() == attendance::schedule_refusal(attendance::schedule_error::not_assigned));
}

TEST_CASE("Remove asks, then the student leaves the figures", "[schedules_view][students]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	const auto                  ana = student(f.r, "ana", "Ana");
	const auto                  id  = *f.schedules.create("Build season", "80");
	REQUIRE(
	  f.schedules.add_meeting(id, attendance::meeting{.day = 2026y / November / 16, .start = 15h, .end = 18h}));
	REQUIRE(f.schedules.assign(id, {ana, f.r.ria}, 2026y / November / 1) == 2);

	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	auto&       page    = page_of(*widget);
	auto* const confirm = find_of_type<ui::confirm_popup>(*widget);
	auto* const asked   = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-confirm");
	REQUIRE(confirm != nullptr);
	std::string focus;
	asked->closed().connect([&focus, asked] { focus = asked->focus_after_for_test(); });

	page.remove_student_for_test(ana);
	CHECK(confirm->is_asking("attendance-assignment-remove"));
	CHECK(render(*confirm).find("Remove Ana from Build season?") != std::string::npos);
	CHECK(text_of(*widget, "attendance-assignment-remove-explanation") ==
	      "They are no longer measured against this schedule. Their attendance entries are not touched.");
	{
		const auto html = render(*confirm);
		CHECK(html.find(R"(id="attendance-assignment-remove-safe")") <
		      html.find(R"(id="attendance-assignment-remove-action")"));
	}
	click(*widget, "attendance-assignment-remove-safe");
	CHECK(f.schedules.assignments_of(id).size() == 2);

	page.remove_student_for_test(ana);
	click(*widget, "attendance-assignment-remove-action");
	REQUIRE(f.schedules.assignments_of(id).size() == 1);
	CHECK(toasts.said() == "Removed Ana from Build season.");
	check_still_on(*widget, f.navigated, false);
	const auto html = render(*widget);
	CHECK(html.find(R"(id="attendance-assigned-)" + std::to_string(ana) + '"') == std::string::npos);
	CHECK(html.find(R"(id="attendance-at-risk-)" + std::to_string(ana) + '"') == std::string::npos);
	CHECK(focus == "attendance-assigned-" + std::to_string(f.r.ria) + "-change");

	// The last sends the focus to the section's heading.
	page.remove_student_for_test(f.r.ria);
	click(*widget, "attendance-assignment-remove-action");
	CHECK(f.schedules.assignments_of(id).empty());
	CHECK(focus == "attendance-students-heading");
	CHECK(text_of(*widget, "attendance-students-empty") == "No students are assigned yet.");

	// Refused under the question: the focus goes to the summary.
	REQUIRE(f.schedules.assign(id, {ana}, 2026y / November / 1) == 1);
	page.reload();
	page.remove_student_for_test(ana);
	REQUIRE(confirm->is_asking("attendance-assignment-remove"));
	REQUIRE(f.r.fixture.users.change_role(f.r.coach, auth::role::student, auth::actor::user(f.r.root)) ==
	        auth::admin_error::none);
	click(*widget, "attendance-assignment-remove-action");
	CHECK(page.summary_text() == "You can no longer manage schedules.");
	CHECK(focus == "attendance-schedule-summary");
	CHECK(f.schedules.assignments_of(id).size() == 1);
}

TEST_CASE("without scripts assign is a page and Remove asks in place", "[schedules_view][students]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	const auto        id = *f.schedules.create("Build season", "80");
	CHECK(f.open(attendance::assign_path(id + 1)) == nullptr);
	CHECK(f.open(attendance::assigned_path(id, f.r.sam)) == nullptr);
	{
		auto       widget = f.open(attendance::schedule_path(id));
		const auto html   = render(*widget);
		const auto at     = html.find(R"(id="attendance-assign-open")");
		REQUIRE(at != std::string::npos);
		CHECK(html.substr(html.rfind('<', at), 2) == "<a");
		CHECK(html.find(attendance::assign_path(id).substr(1) + '"') != std::string::npos);
	}
	{
		auto widget = f.open(attendance::assign_path(id));
		REQUIRE(widget != nullptr);
		auto& page = page_of(*widget);
		CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-assign-list") != nullptr);
		page.tick_student_for_test(f.r.sam, true);
		page.set_from_for_test("2026-11-02");
		page.assign_for_test();
		REQUIRE(f.schedules.assignments_of(id).size() == 1);
		CHECK(app.internalPath() == attendance::schedule_path(id));
		REQUIRE(f.carried.has_value());
		CHECK(f.carried->text == "Assigned 1 student.");
		CHECK(f.carried->focus_id == "attendance-assign-open");
	}
	{
		auto       widget = f.open(attendance::schedule_path(id));
		const auto html   = render(*widget);
		const auto at     = html.find(R"(id="attendance-assigned-)" + std::to_string(f.r.sam) + R"(-change")");
		REQUIRE(at != std::string::npos);
		CHECK(html.substr(html.rfind('<', at), 2) == "<a");
		CHECK(html.find(attendance::assigned_path(id, f.r.sam).substr(1) + '"') != std::string::npos);
	}
	{
		auto widget = f.open(attendance::assigned_path(id, f.r.sam));
		REQUIRE(widget != nullptr);
		auto& page = page_of(*widget);
		CHECK(f.value_of(*widget, "attendance-assigned-from") == "2026-11-02");
		type_into(*widget, "attendance-assigned-from", "2026-11-03");
		page.save_change_for_test();
		CHECK(f.schedules.assignments_of(id)[0].from == 2026y / November / 3);
		CHECK(f.carried->text == "Saved.");
		CHECK(f.carried->focus_id == "attendance-assigned-" + std::to_string(f.r.sam) + "-change");
	}
	{
		auto  widget = f.open(attendance::schedule_path(id));
		auto& page   = page_of(*widget);
		page.remove_student_for_test(f.r.sam);
		// In place, in the Students section, not in the popup.
		CHECK_FALSE(find_of_type<ui::confirm_popup>(*widget)->is_open());
		auto* const section = find_by_id<Wt::WWidget>(*widget, "attendance-students");
		REQUIRE(section != nullptr);
		const auto html   = render(*section);
		const auto safe   = html.find(R"(id="attendance-assignment-remove-safe")");
		const auto action = html.find(R"(id="attendance-assignment-remove-action")");
		REQUIRE(safe != std::string::npos);
		REQUIRE(action != std::string::npos);
		CHECK(safe < action);
		CHECK(html.substr(html.rfind('<', safe), html.find('>', safe) - html.rfind('<', safe)).find("autofocus") !=
		      std::string::npos);
		click(*widget, "attendance-assignment-remove-action");
		CHECK(f.schedules.assignments_of(id).empty());
		CHECK(text_of(*widget, "attendance-students-empty") == "No students are assigned yet.");
	}
}

namespace
{
	// The Save `save_id` follows a form (ui::follow_dirty), and that form is
	// tracked (ui::track_dirty), as rendered.
	void check_save_follows_form(Wt::WWidget& root, const std::string& save_id, const std::string& label)
	{
		const auto form_id = attribute_of(root, save_id, "data-dirty-for");
		REQUIRE_FALSE(form_id.empty());
		CHECK(attribute_of(root, form_id, "data-dirty-form") == "1");
		CHECK(attribute_of(root, save_id, "data-clean-disabled") == "1");
		CHECK(attribute_of(root, save_id, "data-dirty-label") == label);
		// And it is inside the form it follows, so the form's own Enter and
		// its dirty state are the button's.
		auto* const form = find_by_id<Wt::WWidget>(root, form_id);
		auto* const save = find_by_id<Wt::WWidget>(root, save_id);
		REQUIRE(form != nullptr);
		REQUIRE(save != nullptr);
		bool inside = false;
		for(auto* at = save->parent(); at != nullptr; at = at->parent())
		{
			inside = inside || at == form;
		}
		CHECK(inside);
	}
} // namespace

TEST_CASE("every schedule form's Save follows its form", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	{
		auto widget = f.open_list();
		click(*widget, "attendance-schedule-new-open");
		check_save_follows_form(*widget, "attendance-schedule-create", "Create schedule");
	}
	const auto id = *f.schedules.create("Build season", "80");
	const auto mid =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h});
	REQUIRE(f.schedules.assign(id, {f.r.ria}, 2026y / November / 1) == 1);
	auto widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);

	page.open_edit_for_test();
	check_save_follows_form(*widget, "attendance-schedule-save", "Save");
	page.open_meeting_edit_for_test(mid);
	check_save_follows_form(*widget, "attendance-meeting-save", "Save");
	page.open_change_for_test(f.r.ria);
	check_save_follows_form(*widget, "attendance-assigned-save", "Save");
}

TEST_CASE("without scripts the schedule forms' Save follows the form too", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	{
		auto widget = f.open(std::string{attendance::new_schedule_path});
		REQUIRE(widget != nullptr);
		check_save_follows_form(*widget, "attendance-schedule-create", "Create schedule");
		CHECK(attribute_of(*widget, "attendance-schedule-threshold", "type") == "number");
	}
	const auto id     = *f.schedules.create("Build season", "80");
	auto       widget = f.open(attendance::schedule_edit_path(id));
	REQUIRE(widget != nullptr);
	check_save_follows_form(*widget, "attendance-schedule-save", "Save");
	CHECK(attribute_of(*widget, "attendance-schedule-threshold", "type") == "number");
}

TEST_CASE("a pattern whose every date the clocks skip says so", "[schedules_view][meetings]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = *f.schedules.create("Sundays", "80");
	auto                       widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	// 2027-03-14 in Chicago: 2:00 to 3:00 does not happen, and it is the
	// only Sunday in the range.
	page.open_pattern_for_test();
	page.fill_pattern_for_test({std::chrono::Sunday}, "02:00", "02:30", "2027-03-14", "2027-03-20");
	page.pattern_next_for_test();
	CHECK(text_of(*widget, "attendance-schedule-dialog-summary") ==
	      "No meetings to add: every date falls in the hour the clocks skip.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-pattern-count") == nullptr);
	CHECK(f.schedules.meetings_of(id).empty());
}

// ---- Folds, counts and today (spec 2026-12-18-schedule-tabs-design.md,
// goals 4 to 7) -------------------------------------------------------------

namespace
{
	// The <details> inside the disclosure wrapper `id`, as rendered: its
	// opening tag up to the end of its <summary>.
	std::string details_of(const std::string& html, const std::string& id)
	{
		const auto at = html.find(R"(id=")" + id + '"');
		REQUIRE(at != std::string::npos);
		const auto start = html.find("<details", at);
		REQUIRE(start != std::string::npos);
		const auto end = html.find("</summary>", start);
		REQUIRE(end != std::string::npos);
		return html.substr(start, end - start);
	}

	bool drawn_open(const std::string& html, const std::string& id)
	{
		const auto d = details_of(html, id);
		return d.substr(0, d.find('>')).find("open=") != std::string::npos;
	}

	// A schedule of five ended meetings (Nov 16-20, 3 h each) and one to come
	// (Nov 30), with Amy at all five (Met), Bo at four (On track) and, when
	// asked, Ria at three and 2 h 41 m (Close).
	long long risk_schedule(schedules_fixture& f, bool with_ria)
	{
		const auto amy = student(f.r, "amy", "Amy");
		const auto bo  = student(f.r, "bo", "Bo");
		const auto id  = *f.schedules.create("Build season", "80");
		for(const auto day: {2026y / November / 16, 2026y / November / 17, 2026y / November / 18,
		                     2026y / November / 19, 2026y / November / 20, 2026y / November / 30})
		{
			REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = day, .start = 15h, .end = 18h}));
		}
		const std::vector<year_month_day> ended{2026y / November / 16, 2026y / November / 17, 2026y / November / 18,
		                                        2026y / November / 19, 2026y / November / 20};
		for(std::size_t i = 0; i < 5; ++i)
		{
			attend(f.r, amy, ended[i], 15h, 18h);
			if(i < 4)
			{
				attend(f.r, bo, ended[i], 15h, 18h);
			}
			if(with_ria && i < 3)
			{
				attend(f.r, f.r.ria, ended[i], 15h, 18h);
			}
		}
		std::vector<long long> who{amy, bo};
		if(with_ria)
		{
			attend(f.r, f.r.ria, ended[3], 15h, 17h + 41min);
			who.push_back(f.r.ria);
		}
		REQUIRE(f.schedules.assign(id, who, 2026y / November / 1) == static_cast<int>(who.size()));
		return id;
	}

	// Meetings on the given days of `month`, 3:00 to 6:00 pm.
	void meetings_on(schedules_fixture& f, long long id, year_month month, std::initializer_list<unsigned> days)
	{
		for(const auto d: days)
		{
			REQUIRE(f.schedules.add_meeting(
			  id, attendance::meeting{.day = month / std::chrono::day{d}, .start = 15h, .end = 18h}));
		}
	}
} // namespace

TEST_CASE("At risk folds, open when anyone is Close, its counts in the summary", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = risk_schedule(f, true);
	auto                       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(drawn_open(html, "attendance-at-risk-fold"));
	const auto summary = details_of(html, "attendance-at-risk-fold");
	// The heading, then a pill per standing present, in the spec's order.
	const auto heading = summary.find(R"(<h3 id="attendance-at-risk-heading")");
	const auto close   = summary.find("1 Close");
	const auto on      = summary.find("1 On track");
	const auto met     = summary.find("1 Met");
	REQUIRE(heading != std::string::npos);
	REQUIRE(close != std::string::npos);
	REQUIRE(on != std::string::npos);
	REQUIRE(met != std::string::npos);
	CHECK(heading < close);
	CHECK(close < on);
	CHECK(on < met);
	CHECK(summary.find("0 ") == std::string::npos);
	CHECK(summary.find("lettering-standing-close") != std::string::npos);
	CHECK(summary.find("lettering-standing-on-track") != std::string::npos);
	CHECK(summary.find("lettering-standing-met") != std::string::npos);
	CHECK(text_of(*widget, "attendance-at-risk-heading") == "At risk");
	// The students and Assign follow it, outside any fold.
	const auto fold_end = html.find("</details>", html.find(R"(id="attendance-at-risk-fold")"));
	const auto students = html.find(R"(id="attendance-students")");
	REQUIRE(students != std::string::npos);
	CHECK(fold_end < students);
	CHECK(html.find("<details", students) == std::string::npos);
}

TEST_CASE("At risk is drawn closed when nobody is Close", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = risk_schedule(f, false);
	auto                       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK_FALSE(drawn_open(html, "attendance-at-risk-fold"));
	CHECK(details_of(html, "attendance-at-risk-fold").find("1 On track") != std::string::npos);
}

TEST_CASE("with nobody assigned, At risk is no fold", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id     = *f.schedules.create("Camp", "75");
	auto                       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	CHECK(text_of(*widget, "attendance-at-risk-empty") == "No students are assigned yet.");
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-at-risk-fold") == nullptr);
}

TEST_CASE("each month folds: the current one open, the ones before and after closed", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2026y / November, {30});
	meetings_on(f, id, 2026y / December, {1, 3, 7, 9, 14, 16, 18, 21});
	meetings_on(f, id, 2027y / January, {4});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK_FALSE(drawn_open(html, "attendance-meetings-2026-11-fold"));
	CHECK(drawn_open(html, "attendance-meetings-2026-12-fold"));
	CHECK_FALSE(drawn_open(html, "attendance-meetings-2027-01-fold"));
	CHECK(text_of(*widget, "attendance-meetings-2026-12") == "December 2026");
	const auto summary = details_of(html, "attendance-meetings-2026-12-fold");
	CHECK(summary.find(R"(<h4 id="attendance-meetings-2026-12")") != std::string::npos);
	CHECK(summary.find(" (8 meetings)") != std::string::npos);
	CHECK(details_of(html, "attendance-meetings-2026-11-fold").find(" (1 meeting)") != std::string::npos);
}

TEST_CASE("the next month is open when the coming week reaches into it", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 27, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2027y / January, {2});
	meetings_on(f, id, 2027y / February, {1});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(drawn_open(html, "attendance-meetings-2027-01-fold"));
	CHECK_FALSE(drawn_open(html, "attendance-meetings-2027-02-fold"));
}

TEST_CASE("a meeting today is tinted and tagged", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2026y / December, {17, 18, 21});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html  = render(*widget);
	const auto today = f.schedules.meetings_of(id)[1].id;
	const auto at    = html.find(R"(<tr id="attendance-meeting-)" + std::to_string(today) + '"');
	REQUIRE(at != std::string::npos);
	const auto row = html.substr(at, html.find("</tr>", at) - at);
	CHECK(row.find("attendance-meeting-today") != std::string::npos);
	CHECK(cells_of(row)[0] == "Today, Fri, Dec 18 · 3:00 pm – 6:00 pm");
	CHECK(html.find("attendance-meeting-today", html.find("</tr>", at)) == std::string::npos);
	CHECK(html.find(R"(id="attendance-meetings-today")") == std::string::npos);
}

TEST_CASE("with no meeting today, a row says so in its place", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2026y / December, {17, 21});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html     = render(*widget);
	const auto meetings = f.schedules.meetings_of(id);
	const auto before   = html.find(R"(<tr id="attendance-meeting-)" + std::to_string(meetings[0].id) + '"');
	const auto none     = html.find(R"(id="attendance-meetings-today")");
	const auto after    = html.find(R"(<tr id="attendance-meeting-)" + std::to_string(meetings[1].id) + '"');
	REQUIRE(none != std::string::npos);
	CHECK(before < none);
	CHECK(none < after);
	CHECK(cells_of(html.substr(none, html.find("</tr>", none) - none)) ==
	      std::vector<std::string>{"Today — no meeting"});
}

TEST_CASE("with no month drawn for today, nothing marks it", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2026y / November, {30});
	meetings_on(f, id, 2027y / January, {4});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-meetings-today") == nullptr);
}

TEST_CASE("a fold the person toggled is kept through a redraw", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2026y / November, {30});
	meetings_on(f, id, 2026y / December, {1, 18});
	{
		auto widget = f.open(attendance::schedule_dates_path(id));
		REQUIRE(widget != nullptr);
		auto& page = page_of(*widget);
		page.fold_toggled_for_test("attendance-meetings-2026-11-fold", 1);
		page.fold_toggled_for_test("attendance-meetings-2026-12-fold", 0);
		// Anything else is not a fold of this page, and is ignored.
		page.fold_toggled_for_test("attendance-meetings-2026-13-fold", 1);
		page.fold_toggled_for_test("documents-heading-fold-1", 1);
		page.remove_meeting_for_test(f.schedules.meetings_of(id)[1].id);
		click(*widget, "attendance-meeting-remove-action");
		REQUIRE(f.schedules.meetings_of(id).size() == 2);
		const auto html = render(*widget);
		CHECK(drawn_open(html, "attendance-meetings-2026-11-fold"));
		// The default would draw today's month open: the person closed it.
		CHECK_FALSE(drawn_open(html, "attendance-meetings-2026-12-fold"));
		CHECK(attribute_of(*widget, "attendance-meetings-2026-11-fold", "data-schedule-fold-open") == "1");
	}
	// A month the page did not draw is not one of its folds, though it reads
	// as a month: a forged report for it is not kept, so the month, once it
	// has a meeting, is drawn as its default says (closed: neither today's
	// month nor reached by the coming week).
	auto  widget = f.open(attendance::schedule_dates_path(id));
	auto& page   = page_of(*widget);
	page.fold_toggled_for_test("attendance-meetings-2027-02-fold", 1);
	meetings_on(f, id, 2027y / February, {1});
	page.reload();
	CHECK_FALSE(drawn_open(render(*widget), "attendance-meetings-2027-02-fold"));
}

TEST_CASE("At risk closed by the person stays closed through a redraw", "[schedules_view][folds]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	// Ria is Close, so At risk's default is open: only the person's toggle
	// can draw it closed.
	const auto id     = risk_schedule(f, true);
	auto       widget = f.open(attendance::schedule_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	REQUIRE(drawn_open(render(*widget), "attendance-at-risk-fold"));
	page.fold_toggled_for_test("attendance-at-risk-fold", 0);
	page.reload();
	CHECK_FALSE(drawn_open(render(*widget), "attendance-at-risk-fold"));
	page.fold_toggled_for_test("attendance-at-risk-fold", 1);
	page.reload();
	CHECK(drawn_open(render(*widget), "attendance-at-risk-fold"));
}

// ---- Extra credit on the Dates tab (spec 2026-12-18-extra-credit-design.md) ----

namespace
{
	// The cells of the <tr> whose id is `row_id`, as rendered.
	std::vector<std::string> cells_of_row(const std::string& html, const std::string& row_id)
	{
		const auto at = html.find(R"(<tr id=")" + row_id + '"');
		REQUIRE(at != std::string::npos);
		return cells_of(html.substr(at, html.find("</tr>", at) - at));
	}
} // namespace

TEST_CASE("a window is a row in its month, tagged, and counted in the summary and facts",
          "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h}));
	const auto w = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / February / 3, .start = 15h, .end = 16h + 20min});
	const auto row_id = "attendance-extra-" + std::to_string(w);
	{
		auto       widget = f.open(attendance::schedule_dates_path(id));
		const auto html   = render(*widget);
		// A month of the window alone is drawn, and counts it alone.
		CHECK(details_of(html, "attendance-meetings-2027-02-fold").find(" (1 extra credit)") != std::string::npos);
		CHECK(details_of(html, "attendance-meetings-2027-01-fold").find(" (1 meeting)") != std::string::npos);
		const auto cells = cells_of_row(html, row_id);
		REQUIRE(cells.size() == 3);
		CHECK(cells[0].find("Wed, Feb 3 · 3:00 pm – 4:20 pm") == 0);
		CHECK(cells[0].find("Extra credit") != std::string::npos);
		CHECK(cells[0].find("Inside a meeting") == std::string::npos);
		CHECK(cells[1] == "1 h 20 min");
		CHECK(html.find(R"(id=")" + row_id + R"(-edit")") != std::string::npos);
		CHECK(html.find(R"(id=")" + row_id + R"(-remove")") != std::string::npos);
		// The window moves neither end of the span.
		CHECK(text_of(*widget, "attendance-schedule-facts") ==
		      "Needs 80% of scheduled time · Jan 4, 2027 · 1 meeting, 1 extra-credit window");
		// "Add extra credit…" follows "Add one meeting…".
		const auto add = html.find(R"(id="attendance-extra-new-open")");
		REQUIRE(add != std::string::npos);
		CHECK(html.find(R"(id="attendance-meeting-new-open")") < add);
	}
	const auto morning =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / February / 3, .start = 9h, .end = 10h});
	REQUIRE(f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / February / 10, .start = 15h, .end = 16h}));
	auto       widget = f.open(attendance::schedule_dates_path(id));
	const auto html   = render(*widget);
	CHECK(details_of(html, "attendance-meetings-2027-02-fold").find(" (1 meeting, 2 extra credits)") !=
	      std::string::npos);
	// Among the meetings, by day and time.
	CHECK(html.find(R"(<tr id="attendance-meeting-)" + std::to_string(morning) + '"') <
	      html.find(R"(<tr id=")" + row_id + '"'));
	CHECK(text_of(*widget, "attendance-schedule-facts") ==
	      "Needs 80% of scheduled time · Jan 4, 2027 to Feb 3, 2027 · 2 meetings, 2 extra-credit windows");
}

namespace
{
	// The <tr> with this id, as rendered.
	std::string row_with_id(const std::string& html, const std::string& row_id)
	{
		const auto at = html.find(R"(<tr id=")" + row_id + '"');
		REQUIRE(at != std::string::npos);
		return html.substr(at, html.find("</tr>", at) - at);
	}
} // namespace

TEST_CASE("a window today takes today's place, with no Today — no meeting row", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2026y / December, {17, 21});
	const auto w = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2026y / December / 18, .start = 15h, .end = 17h});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find(R"(id="attendance-meetings-today")") == std::string::npos);
	const auto row = row_with_id(html, "attendance-extra-" + std::to_string(w));
	CHECK(row.find("attendance-meeting-today") != std::string::npos);
	CHECK(cells_of(row)[0].rfind("Today, Fri, Dec 18 · 3:00 pm – 5:00 pm", 0) == 0);
	// Only that row is today's.
	for(const auto& m: f.schedules.meetings_of(id))
	{
		CHECK(row_with_id(html, "attendance-meeting-" + std::to_string(m.id)).find("attendance-meeting-today") ==
		      std::string::npos);
	}
}

TEST_CASE("a meeting and a window today are both today's", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	const auto m =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2026y / December / 18, .start = 15h, .end = 18h});
	const auto w = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2026y / December / 18, .start = 9h, .end = 10h});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find(R"(id="attendance-meetings-today")") == std::string::npos);
	for(const auto& row_id: {"attendance-meeting-" + std::to_string(m), "attendance-extra-" + std::to_string(w)})
	{
		INFO(row_id);
		const auto row = row_with_id(html, row_id);
		CHECK(row.find("attendance-meeting-today") != std::string::npos);
		CHECK(cells_of(row)[0].rfind("Today, Fri, Dec 18", 0) == 0);
	}
}

TEST_CASE("with neither a meeting nor a window today, the Today — no meeting row stays", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2026y / December / 18, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	meetings_on(f, id, 2026y / December, {17});
	const auto w = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2026y / December / 21, .start = 15h, .end = 17h});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html  = render(*widget);
	const auto none  = html.find(R"(id="attendance-meetings-today")");
	const auto after = html.find(R"(<tr id="attendance-extra-)" + std::to_string(w) + '"');
	REQUIRE(none != std::string::npos);
	CHECK(none < after);
	CHECK(row_with_id(html, "attendance-extra-" + std::to_string(w)).find("attendance-meeting-today") ==
	      std::string::npos);
}

TEST_CASE("a window a later meeting covers says it adds nothing", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	const auto w  = *f.schedules.add_extra_credit(
    id, attendance::extra_credit{.day = 2027y / January / 4, .start = 16h, .end = 17h});
	REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h}));
	auto       widget = f.open(attendance::schedule_dates_path(id));
	const auto cells  = cells_of_row(render(*widget), "attendance-extra-" + std::to_string(w));
	REQUIRE(cells.size() == 3);
	CHECK(cells[0].find("Inside a meeting: adds nothing") != std::string::npos);
}

TEST_CASE("add, edit and remove a window in the popup", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment  environment;
	Wt::WApplication            app{environment};
	test_support::toast_capture toasts;
	schedules_fixture           f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h}));
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page   = page_of(*widget);
	auto* dialog = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog");
	REQUIRE(dialog != nullptr);

	page.open_extra_new_for_test();
	CHECK(dialog->is_open());
	CHECK(render(*dialog).find("Add extra credit") != std::string::npos);
	// Ends before it starts: on the Ends field.
	page.fill_extra_for_test("2027-01-04", "19:00", "18:30");
	page.save_extra_for_test();
	CHECK(text_of(*widget, "attendance-extra-end-error") ==
	      "An extra-credit window must end after it starts, on the same day.");
	// Wholly inside the meeting: refused.
	page.fill_extra_for_test("2027-01-04", "15:30", "17:00");
	page.save_extra_for_test();
	CHECK(text_of(*widget, "attendance-schedule-dialog-summary") ==
	      "This time is all inside meetings, so it adds no extra credit.");
	CHECK(f.schedules.extra_credit_of(id).empty());
	// Partly inside: accepted.
	page.fill_extra_for_test("2027-01-04", "17:00", "19:00");
	page.save_extra_for_test();
	CHECK(toasts.said() == "Added the extra-credit window.");
	CHECK_FALSE(dialog->is_open());
	check_still_on(*widget, f.navigated, true);
	auto windows = f.schedules.extra_credit_of(id);
	REQUIRE(windows.size() == 1);
	const auto w = windows.front().id;
	CHECK(windows.front().start == 17h);
	CHECK(windows.front().end == 19h);

	page.open_extra_edit_for_test(w);
	CHECK(render(*dialog).find("Edit extra credit") != std::string::npos);
	CHECK(f.value_of(*widget, "attendance-extra-date") == "2027-01-04");
	CHECK(f.value_of(*widget, "attendance-extra-start") == "17:00");
	CHECK(f.value_of(*widget, "attendance-extra-end") == "19:00");
	page.fill_extra_for_test("2027-01-05", "10:00", "11:00");
	page.save_extra_for_test();
	CHECK(toasts.said() == "Saved.");
	windows = f.schedules.extra_credit_of(id);
	REQUIRE(windows.size() == 1);
	CHECK(windows.front().day == 2027y / January / 5);
	CHECK(windows.front().start == 10h);

	auto* const confirm = find_of_type<ui::confirm_popup>(*widget);
	REQUIRE(confirm != nullptr);
	page.remove_extra_for_test(w);
	CHECK(confirm->is_asking("attendance-extra-remove"));
	CHECK(render(*confirm).find("Remove this extra-credit window?") != std::string::npos);
	CHECK(text_of(*widget, "attendance-extra-remove-explanation") == "Students lose the credit it gave them.");
	CHECK(render(*confirm).find("Keep it") != std::string::npos);
	click(*widget, "attendance-extra-remove-action");
	CHECK(f.schedules.extra_credit_of(id).empty());
	CHECK(toasts.said() == "Removed the extra-credit window.");
	check_still_on(*widget, f.navigated, true);
}

TEST_CASE("two windows on one day are named by their times", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	REQUIRE(f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 4, .start = 9h, .end = 10h}));
	REQUIRE(f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 4, .start = 16h, .end = 18h}));
	auto       widget = f.open(attendance::schedule_dates_path(id));
	const auto html   = render(*widget);
	for(const std::string when: {"Mon, Jan 4 · 9:00 am – 10:00 am", "Mon, Jan 4 · 4:00 pm – 6:00 pm"})
	{
		INFO(when);
		const auto hidden = R"(<span class="visually-hidden"> the extra credit on )" + when + "</span>";
		// Edit and Remove each.
		const auto first = html.find(hidden);
		REQUIRE(first != std::string::npos);
		CHECK(html.find(hidden, first + 1) != std::string::npos);
	}
	CHECK(html.find("the extra credit on Jan 4, 2027") == std::string::npos);
}

TEST_CASE("removing a row sends the focus to the month's next row of either kind, else the one before",
          "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	const auto w1 = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 4, .start = 9h, .end = 10h});
	const auto m1 =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h});
	const auto w2 = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 20, .start = 9h, .end = 10h});
	const auto m2 =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 25, .start = 15h, .end = 18h});
	// Another month's row is never the one focused.
	REQUIRE(f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / February / 1, .start = 15h, .end = 18h}));
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto&       page  = page_of(*widget);
	auto* const asked = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-confirm");
	REQUIRE(asked != nullptr);
	std::string focus;
	asked->closed().connect([&focus, asked] { focus = asked->focus_after_for_test(); });
	const auto edit_of = [](std::string_view kind, long long row) {
		return "attendance-" + std::string{kind} + "-" + std::to_string(row) + "-edit";
	};

	// A window followed by a meeting: the meeting.
	page.remove_extra_for_test(w1);
	click(*widget, "attendance-extra-remove-action");
	CHECK(focus == edit_of("meeting", m1));
	// A meeting followed by a window: the window.
	page.remove_meeting_for_test(m1);
	click(*widget, "attendance-meeting-remove-action");
	CHECK(focus == edit_of("extra", w2));
	// The month's last row: the one before it.
	page.remove_meeting_for_test(m2);
	click(*widget, "attendance-meeting-remove-action");
	CHECK(focus == edit_of("extra", w2));
	// Nothing left in the month: the heading.
	page.remove_extra_for_test(w2);
	click(*widget, "attendance-extra-remove-action");
	CHECK(focus == "attendance-meetings-heading");
}

TEST_CASE("rows starting at one minute: the focus after a remove follows the drawn order",
          "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	// Two windows added before the meeting, all three starting at 15:00.
	const auto w1 = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 4, .start = 15h, .end = 20h});
	const auto w2 = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 4, .start = 15h, .end = 19h});
	const auto m =
	  *f.schedules.add_meeting(id, attendance::meeting{.day = 2027y / January / 4, .start = 15h, .end = 18h});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	const auto row  = [&html](std::string_view kind, long long rid) {
    return html.find(R"(<tr id="attendance-)" + std::string{kind} + "-" + std::to_string(rid) + '"');
	};
	// Drawn: the meeting, then the windows by id.
	REQUIRE(row("meeting", m) != std::string::npos);
	CHECK(row("meeting", m) < row("extra", w1));
	CHECK(row("extra", w1) < row("extra", w2));

	auto&       page  = page_of(*widget);
	auto* const asked = find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-confirm");
	REQUIRE(asked != nullptr);
	std::string focus;
	asked->closed().connect([&focus, asked] { focus = asked->focus_after_for_test(); });
	// The meeting goes: the next drawn row, the first window.
	page.remove_meeting_for_test(m);
	click(*widget, "attendance-meeting-remove-action");
	CHECK(focus == "attendance-extra-" + std::to_string(w1) + "-edit");
}

TEST_CASE("a window removed in another tab answers its Edit and Remove", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	const auto w  = *f.schedules.add_extra_credit(
    id, attendance::extra_credit{.day = 2027y / January / 4, .start = 16h, .end = 17h});
	auto widget = f.open(attendance::schedule_dates_path(id));
	REQUIRE(widget != nullptr);
	auto& page = page_of(*widget);
	page.open_extra_edit_for_test(w);
	REQUIRE(f.schedules.remove_extra_credit(id, w));
	page.fill_extra_for_test("2027-01-05", "16:00", "18:00");
	page.save_extra_for_test();
	CHECK(page.summary_text() == "That extra-credit window no longer exists.");
	CHECK_FALSE(find_by_id<ui::modal_dialog>(*widget, "attendance-schedule-dialog")->is_open());
	CHECK(f.schedules.extra_credit_of(id).empty());
	// Redrawn without the row.
	CHECK(render(*widget).find(R"(id="attendance-extra-)" + std::to_string(w) + '"') == std::string::npos);

	const auto v = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 6, .start = 16h, .end = 17h});
	page.reload();
	REQUIRE(f.schedules.remove_extra_credit(id, v));
	page.open_extra_edit_for_test(v);
	CHECK(page.summary_text() == "That extra-credit window no longer exists.");
	page.remove_extra_for_test(v);
	CHECK(page.summary_text() == "That extra-credit window no longer exists.");
}

TEST_CASE("without scripts a window's add and edit are pages, and Remove asks in place", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication  app{environment};
	schedules_fixture f;
	f.r.now       = local(2027y / January / 1, 12h);
	const auto id = *f.schedules.create("Build season", "80");
	{
		auto       widget = f.open(attendance::schedule_dates_path(id));
		const auto html   = render(*widget);
		const auto at     = html.find(R"(id="attendance-extra-new-open")");
		REQUIRE(at != std::string::npos);
		CHECK(html.substr(html.rfind('<', at), 2) == "<a");
		CHECK(html.find(attendance::extra_new_path(id).substr(1) + '"') != std::string::npos);
	}
	{
		auto widget = f.open(attendance::extra_new_path(id));
		REQUIRE(widget != nullptr);
		CHECK(text_of(*widget, "attendance-extra-form-heading") == "Add extra credit");
		auto& page = page_of(*widget);
		page.fill_extra_for_test("2027-01-04", "15:00", "17:00");
		page.save_extra_for_test();
		REQUIRE(f.schedules.extra_credit_of(id).size() == 1);
		CHECK(app.internalPath() == attendance::schedule_dates_path(id));
		REQUIRE(f.carried.has_value());
		CHECK(f.carried->text == "Added the extra-credit window.");
	}
	const auto w = f.schedules.extra_credit_of(id).front().id;
	CHECK(f.open(attendance::extra_path(id, w + 1)) == nullptr);
	{
		auto widget = f.open(attendance::extra_path(id, w));
		REQUIRE(widget != nullptr);
		CHECK(text_of(*widget, "attendance-extra-form-heading") == "Edit extra credit");
		auto& page = page_of(*widget);
		CHECK(f.value_of(*widget, "attendance-extra-start") == "15:00");
		page.fill_extra_for_test("2027-01-04", "16:00", "17:00");
		page.save_extra_for_test();
		CHECK(f.schedules.extra_credit_of(id).front().start == 16h);
		CHECK(f.carried->text == "Saved.");
		CHECK(f.carried->focus_id == "attendance-extra-" + std::to_string(w) + "-edit");
		CHECK(app.internalPath() == attendance::schedule_dates_path(id));
	}
	{
		auto widget = f.open(attendance::extra_path(id, w));
		REQUIRE(widget != nullptr);
		REQUIRE(f.schedules.remove_extra_credit(id, w));
		auto& page = page_of(*widget);
		page.fill_extra_for_test("2027-01-04", "16:00", "18:00");
		page.save_extra_for_test();
		CHECK(page.summary_text() == "That extra-credit window no longer exists.");
		CHECK(find_by_id<Wt::WWidget>(*widget, "attendance-extra-date") == nullptr);
	}
	const auto v = *f.schedules.add_extra_credit(
	  id, attendance::extra_credit{.day = 2027y / January / 4, .start = 16h, .end = 17h});
	{
		auto  widget = f.open(attendance::schedule_dates_path(id));
		auto& page   = page_of(*widget);
		app.setInternalPath(attendance::schedule_dates_path(id), false);
		f.navigated.reset();
		page.remove_extra_for_test(v);
		const auto html   = render(*widget);
		const auto safe   = html.find(R"(id="attendance-extra-remove-safe")");
		const auto action = html.find(R"(id="attendance-extra-remove-action")");
		REQUIRE(safe != std::string::npos);
		REQUIRE(action != std::string::npos);
		CHECK(safe < action);
		click(*widget, "attendance-extra-remove-action");
		CHECK(f.schedules.extra_credit_of(id).empty());
		CHECK_FALSE(f.navigated.has_value());
		CHECK(app.internalPath() == attendance::schedule_dates_path(id));
	}
}

TEST_CASE("the no-zone screen answers the extra-credit pages too", "[schedules_view][extra]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	const auto                 w  = *f.schedules.add_extra_credit(
    id, attendance::extra_credit{.day = 2027y / January / 4, .start = 16h, .end = 17h});
	zone_unset_in_scope unset;
	for(const auto& path: {attendance::extra_new_path(id), attendance::extra_path(id, w)})
	{
		INFO(path);
		auto widget = f.open(path);
		REQUIRE(widget != nullptr);
		const auto html = render(*widget);
		CHECK(html.find(R"(id="attendance-no-zone")") != std::string::npos);
		CHECK(html.find("attendance-extra-date") == std::string::npos);
	}
	CHECK(f.open(attendance::extra_path(id, w + 1)) == nullptr);
}
