#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <optional>
#include <string>

#include "admin_test_fixture.hpp"
#include "attendance_record_fixture.hpp"
#include "attendance/attendance_routes.hpp"
#include "attendance/schedule_db.hpp"
#include "attendance/schedules_view.hpp"
#include "attendance/team_clock.hpp"
#include "auth/role.hpp"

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

		std::unique_ptr<Wt::WWidget> open(const std::string& path)
		{
			auto ctx         = r.fixture.context();
			ctx.attendance   = &r.store;
			ctx.carry_notice = [this](admin::carried_notice notice) { carried = std::move(notice); };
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
	CHECK(form.find("Share of scheduled time needed to letter (%)") != std::string::npos);
	CHECK(form.find(R"(inputmode="numeric")") != std::string::npos);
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

TEST_CASE("the screen shows the no-zone sentence while the zone is unset", "[schedules_view]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	schedules_fixture          f;
	const auto                 id = *f.schedules.create("Build season", "80");
	{
		zone_unset_in_scope unset;
		for(const auto& path: {std::string{attendance::schedules_root}, std::string{attendance::new_schedule_path},
		                       attendance::schedule_path(id)})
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
