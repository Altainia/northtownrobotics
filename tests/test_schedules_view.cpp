#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <functional>
#include <optional>
#include <string>

#include "admin_test_fixture.hpp"
#include "attendance_record_fixture.hpp"
#include "attendance/attendance_routes.hpp"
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
	CHECK(cells_of(at_risk_row(html, amy))[4] == "Met");
	CHECK(cells_of(at_risk_row(html, f.r.sam))[4] == "Can't reach");
	CHECK(cells_of(at_risk_row(html, bo))[4] == "On track");

	CHECK(text_of(*widget, "attendance-schedule-facts") ==
	      "Needs 80% of scheduled time · Nov 16, 2026 to Nov 30, 2026 · "
	      "6 meetings");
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
