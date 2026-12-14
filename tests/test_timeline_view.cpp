#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WDate.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <chrono>
#include <sstream>
#include <string>
#include <vector>

#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "display/date_format.hpp"
#include "tasks/task_editor.hpp"
#include "tasks/timeline_view.hpp"
#include "tasks_test_fixture.hpp"
#include "actor_check_fixture.hpp"
#include "toast_capture.hpp"

namespace
{
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	std::size_t count_of(const std::string& haystack, const std::string& needle)
	{
		std::size_t n = 0;
		for(auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1))
		{
			++n;
		}
		return n;
	}

	template<class T>
	void collect(Wt::WWidget* w, std::vector<T*>& out)
	{
		if(auto* const hit = dynamic_cast<T*>(w))
		{
			out.push_back(hit);
		}
		if(auto* const c = dynamic_cast<Wt::WContainerWidget*>(w))
		{
			for(int i = 0; i < c->count(); ++i)
			{
				collect<T>(c->widget(i), out);
			}
		}
	}

	template<class T>
	T* with_id(Wt::WWidget& root, const std::string& id)
	{
		std::vector<T*> found;
		collect<T>(&root, found);
		for(auto* const w: found)
		{
			if(w->id() == id)
			{
				return w;
			}
		}
		return nullptr;
	}

	std::string href_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const a = with_id<Wt::WAnchor>(root, id);
		REQUIRE(a != nullptr);
		REQUIRE(a->link().type() == Wt::LinkType::Url);
		return a->link().url();
	}

	// A page link to `path`: its bookmark URL, which carries no session.
	bool links_to(const std::string& url, const std::string& path)
	{
		return url == Wt::WApplication::instance()->bookmarkUrl(path);
	}

	// The table's own markup, without the controls or the popup.
	std::string table_of(const std::string& html)
	{
		const auto start = html.find("<table");
		const auto end   = html.find("</table>");
		REQUIRE(start != std::string::npos);
		REQUIRE(end != std::string::npos);
		return html.substr(start, end - start);
	}

	long long dated_task(tasks::task_db& db, const std::string& title, const Wt::WDate& from, const Wt::WDate& to,
	                     long long type_id = 0, std::vector<long long> assignees = {})
	{
		auto fields         = minimal_task(title);
		fields.start_date   = from;
		fields.end_date     = to;
		fields.type_id      = type_id;
		fields.assignee_ids = std::move(assignees);
		return db.create_task(fields, 1);
	}

	std::chrono::year_month_day ymd(int y, unsigned m, unsigned d)
	{
		return std::chrono::year_month_day{std::chrono::year{y}, std::chrono::month{m}, std::chrono::day{d}};
	}

	// A database, its accounts, and the viewer every view is drawn for.
	struct timeline_fixture
	{
		explicit timeline_fixture(const std::string& stem): file{stem}, db{file.path()}, users{file.path()}
		{
			const auto me = users.create_user("viewer", "Viewer Vee", auth::role::student, auth::actor::system());
			REQUIRE(me.has_value());
			viewer = me->user_id;
		}

		tasks::timeline_options options(Wt::WDate from, int days = 7) const
		{
			tasks::timeline_options o;
			o.spec.from = ui_day(from);
			o.spec.days = days;
			// Outside every window below unless a test says otherwise.
			o.today = Wt::WDate{2000, 1, 1};
			return o;
		}

		static std::chrono::year_month_day ui_day(const Wt::WDate& d)
		{
			return ymd(d.year(), static_cast<unsigned>(d.month()), static_cast<unsigned>(d.day()));
		}

		temp_db        file;
		tasks::task_db db;
		auth::user_db  users;
		long long      viewer{0};
	};
} // namespace

TEST_CASE("the timeline is a table with a caption and scoped headers")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-table"};
	dated_task(fx.db, "Build the drivetrain", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 9});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	const auto           html = render(view);

	CHECK(html.find("<table") != std::string::npos);
	CHECK(html.find("<caption") != std::string::npos);
	CHECK(html.find("scope=\"row\"") != std::string::npos);
	CHECK(html.find("scope=\"col\"") != std::string::npos);
	CHECK(html.find("Build the drivetrain") != std::string::npos);

	// A data table, not a picture of one. If this ever becomes an <svg> the
	// accessibility argument in the spec has been abandoned.
	CHECK(table_of(html).find("<svg") == std::string::npos);
}

TEST_CASE("undated tasks are counted, not silently dropped")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-undated"};
	dated_task(fx.db, "Dated", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});
	fx.db.create_task(minimal_task("Undated one"), 1);
	fx.db.create_task(minimal_task("Undated two"), 1);

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	const auto           html = render(view);

	// altinf omits these silently, so its timeline disagrees with its board
	// about how much work exists.
	CHECK(html.find("2 tasks have no dates and are not shown") != std::string::npos);
}

TEST_CASE("the note is absent, and correctly singular, as the count changes")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-note-count"};
	dated_task(fx.db, "Dated", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});

	{
		tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
		CHECK(render(view).find("have no dates") == std::string::npos);
	}

	fx.db.create_task(minimal_task("Undated"), 1);
	{
		tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
		// Singular. A test that only ever checks the plural passes against a
		// hard-coded "tasks".
		CHECK(render(view).find("1 task has no dates and is not shown") != std::string::npos);
	}
}

TEST_CASE("a task outside the window is not rendered as a bar")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-window"};
	dated_task(fx.db, "Inside", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});
	dated_task(fx.db, "Far future", Wt::WDate{2026, 6, 1}, Wt::WDate{2026, 6, 2});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	const auto           html = render(view);

	CHECK(html.find("Inside") != std::string::npos);
	CHECK(html.find("Far future") == std::string::npos);
}

TEST_CASE("a bar carries its span as CSS custom properties")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-bar"};
	// Days 2 through 4 of a window starting on the 5th.
	dated_task(fx.db, "Spanning", Wt::WDate{2026, 1, 6}, Wt::WDate{2026, 1, 8});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	const auto           html = render(view);

	CHECK(html.find("--bar-start: 1") != std::string::npos);
	CHECK(html.find("--bar-span: 3") != std::string::npos);
	CHECK(html.find("--bar-color: ") != std::string::npos);
	CHECK(html.find("--days: 7") != std::string::npos);

	// On the elements the phone layout reads them from: the row's grid
	// places the bar, and the type's color is set once on its section.
	const auto tag_holding = [&](const std::string& needle) {
		const auto at = html.find(needle);
		REQUIRE(at != std::string::npos);
		const auto open = html.rfind('<', at);
		REQUIRE(open != std::string::npos);
		return html.substr(open, html.find('>', at) - open);
	};
	const auto row_tag = tag_holding("--bar-start: 1");
	CHECK(row_tag.starts_with("<tr "));
	CHECK(row_tag.find("timeline-row") != std::string::npos);
	CHECK(row_tag.find("--bar-span: 3") != std::string::npos);
	const auto section_tag = tag_holding("--bar-color: ");
	CHECK(section_tag.starts_with("<tbody "));
	CHECK(section_tag.find("timeline-section") != std::string::npos);
}

TEST_CASE("the timeline's caption and day headers are in the reader's order")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-format"};

	auto options    = fx.options(Wt::WDate{2026, 11, 30}, 14);
	options.formats = display::date_format{display::date_order::day_first, false};
	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, options};
	const auto           html = render(view);

	CHECK(html.find("Timeline, 30 November to 13 December 2026") != std::string::npos);
	// The weekday's first letter, the rest in its own span, then the day.
	CHECK(html.find(">M<") != std::string::npos);
	CHECK(html.find("timeline-weekday-rest") != std::string::npos);
	CHECK(html.find(">on<") != std::string::npos);
	CHECK(html.find(">30<") != std::string::npos);
	CHECK(html.find("Mon 30 Nov") == std::string::npos);
}

TEST_CASE("a timeline across New Year names both years")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-new-year"};

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 12, 28}, 14)};
	const auto           html = render(view);

	CHECK(html.find("Timeline, December 28, 2026 to January 10, 2027") != std::string::npos);
}

TEST_CASE("the table carries explicit roles")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-roles"};
	const auto       build    = fx.db.create_type("Build", "#336699");
	const auto       outreach = fx.db.create_type("Outreach", "#993366");
	REQUIRE(build.has_value());
	REQUIRE(outreach.has_value());
	dated_task(fx.db, "Drivetrain", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6}, *build);
	dated_task(fx.db, "Arm", Wt::WDate{2026, 1, 6}, Wt::WDate{2026, 1, 7}, *build);
	dated_task(fx.db, "Flyers", Wt::WDate{2026, 1, 7}, Wt::WDate{2026, 1, 8}, *outreach);
	dated_task(fx.db, "Loose end", Wt::WDate{2026, 1, 8}, Wt::WDate{2026, 1, 9});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	const auto           html = render(view);

	for(const auto* const role: {"role=\"table\"", "role=\"rowgroup\"", "role=\"row\"", "role=\"columnheader\"",
	                             "role=\"rowheader\"", "role=\"cell\""})
	{
		CAPTURE(role);
		CHECK(html.find(role) != std::string::npos);
	}
	// One <tbody> per group: Build, Outreach, No type.
	CHECK(count_of(html, "<tbody") == 3);
	CHECK(count_of(html, "scope=\"rowgroup\"") == 3);
	CHECK(html.find("Build (2)") != std::string::npos);
	CHECK(html.find("Outreach (1)") != std::string::npos);
	CHECK(html.find("No type (1)") != std::string::npos);
	CHECK(count_of(html, "timeline-group") >= 3);

	// Every group heading spans the task column and every day.
	std::vector<Wt::WContainerWidget*> cells;
	collect<Wt::WContainerWidget>(&view, cells);
	int headings = 0;
	for(auto* const c: cells)
	{
		if(c->htmlTagName() == "th" && c->attributeValue("scope") == "rowgroup")
		{
			++headings;
			CHECK(c->attributeValue("colspan") == "8");
		}
	}
	CHECK(headings == 3);
}

TEST_CASE("a task name is a page link to its task")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-name-link"};
	const auto       id = dated_task(fx.db, "Drivetrain", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};

	std::vector<Wt::WAnchor*> anchors;
	collect<Wt::WAnchor>(&view, anchors);
	Wt::WAnchor* name = nullptr;
	for(auto* const a: anchors)
	{
		if(a->hasStyleClass("timeline-task-link"))
		{
			name = a;
		}
	}
	REQUIRE(name != nullptr);
	REQUIRE(name->link().type() == Wt::LinkType::Url);
	CHECK(links_to(name->link().url(), "/tasks/" + std::to_string(id)));
	CHECK(name->link().url().find("wtd=") == std::string::npos);
	CHECK(render(view).find("wtd=") == std::string::npos);
}

TEST_CASE("the bar says its real dates and its clipping")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-bar-words"};
	dated_task(fx.db, "Long haul", Wt::WDate{2026, 1, 1}, Wt::WDate{2026, 1, 20});
	dated_task(fx.db, "Inside", Wt::WDate{2026, 1, 6}, Wt::WDate{2026, 1, 7});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	const auto           html = render(view);

	const auto words = display::date_range(ymd(2026, 1, 1), ymd(2026, 1, 20), display::date_format{});
	CHECK(html.find(words + ", starts before this window, continues after this window") != std::string::npos);
	CHECK(html.find("is-clipped-start") != std::string::npos);
	CHECK(html.find("is-clipped-end") != std::string::npos);
	const auto inside = display::date_range(ymd(2026, 1, 6), ymd(2026, 1, 7), display::date_format{});
	CHECK(html.find(">" + inside + "<") != std::string::npos);
}

TEST_CASE("today is marked")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-today"};

	SECTION("inside the window")
	{
		auto options  = fx.options(Wt::WDate{2026, 1, 5});
		options.today = Wt::WDate{2026, 1, 7};
		tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, options};
		const auto           html = render(view);

		std::vector<Wt::WContainerWidget*> cells;
		collect<Wt::WContainerWidget>(&view, cells);
		int marked = 0;
		for(auto* const c: cells)
		{
			if(c->htmlTagName() == "th" && c->hasStyleClass("timeline-today"))
			{
				++marked;
				CHECK(render(*c).find("Today") != std::string::npos);
				CHECK(render(*c).find(">7<") != std::string::npos);
				// Its words, in order: a space after "Today", or a screen
				// reader hears "TodayWed 7".
				std::vector<Wt::WText*> texts;
				collect<Wt::WText>(c, texts);
				std::string words;
				for(auto* const t: texts)
				{
					words += t->text().toUTF8();
				}
				CHECK(words.find("Today Wed") != std::string::npos);
			}
		}
		CHECK(marked == 1);
		CHECK(html.find("--today-column: 2") != std::string::npos);
	}
	SECTION("outside the window")
	{
		tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
		const auto           html = render(view);
		CHECK(html.find("class=\"timeline-today") == std::string::npos);
		CHECK(html.find(" timeline-today") == std::string::npos);
		CHECK(html.find("--today-column") == std::string::npos);
	}
}

TEST_CASE("the controls are links to the right paths")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture     fx{"timeline-controls"};
	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 12, 20}, 30)};

	CHECK(links_to(href_of(view, "timeline-next"), "/tasks/timeline/from/2027-01-19/days/30"));
	CHECK(links_to(href_of(view, "timeline-previous"), "/tasks/timeline/from/2026-11-20/days/30"));
	CHECK(links_to(href_of(view, "timeline-today"), "/tasks/timeline/days/30"));
	CHECK(links_to(href_of(view, "timeline-days-7"), "/tasks/timeline/from/2026-12-20/days/7"));
	CHECK(links_to(href_of(view, "timeline-days-14"), "/tasks/timeline/from/2026-12-20"));
	CHECK(links_to(href_of(view, "timeline-days-30"), "/tasks/timeline/from/2026-12-20/days/30"));
	CHECK(links_to(href_of(view, "timeline-who-mine"), "/tasks/timeline/mine/from/2026-12-20/days/30"));
	CHECK(links_to(href_of(view, "timeline-who-unassigned"), "/tasks/timeline/unassigned/from/2026-12-20/days/30"));
	CHECK(links_to(href_of(view, "timeline-who-all"), "/tasks/timeline/from/2026-12-20/days/30"));

	CHECK(with_id<Wt::WAnchor>(view, "timeline-days-30")->attributeValue("aria-current") == "page");
	CHECK(with_id<Wt::WAnchor>(view, "timeline-days-7")->attributeValue("aria-current").empty());
	CHECK(with_id<Wt::WAnchor>(view, "timeline-who-all")->attributeValue("aria-current") == "page");
	CHECK(with_id<Wt::WAnchor>(view, "timeline-who-mine")->attributeValue("aria-current").empty());

	const auto html = render(view);
	CHECK(html.find("wtd=") == std::string::npos);
	CHECK(html.find("Whose") != std::string::npos);
	CHECK(html.find("Window") != std::string::npos);
	CHECK(html.find(">Everyone<") != std::string::npos);
	CHECK(html.find(">7 days<") != std::string::npos);
	// The header across the year names both years.
	CHECK(html.find("Timeline, December 20, 2026 to January 18, 2027") != std::string::npos);
}

TEST_CASE("no Apply and no window combo")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture     fx{"timeline-no-apply"};
	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	const auto           html = render(view);

	CHECK(html.find("timeline-apply") == std::string::npos);
	CHECK(html.find("timeline-window-size") == std::string::npos);
}

TEST_CASE("the person select lists board users and Show goes there")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-person"};
	const auto       priya = fx.users.create_user("priya", "Priya Shah", auth::role::student, auth::actor::system());
	REQUIRE(priya.has_value());
	// Not a board user: never offered.
	REQUIRE(fx.users.create_user("pat", "Pat Parent", auth::role::parent, auth::actor::system()).has_value());

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 12, 20}, 30)};
	app.setInternalPath("/tasks/timeline/from/2026-12-20/days/30");

	auto* const select = with_id<Wt::WComboBox>(view, "timeline-person");
	REQUIRE(select != nullptr);
	REQUIRE(select->count() == 3);
	CHECK(select->itemText(0).toUTF8() == "Someone else…");
	// By username: priya, viewer.
	CHECK(select->itemText(1).toUTF8() == "Priya Shah");
	CHECK(select->itemText(2).toUTF8() == "Viewer Vee");
	CHECK(render(view).find("Pat Parent") == std::string::npos);

	auto* const show = with_id<Wt::WPushButton>(view, "timeline-person-show");
	REQUIRE(show != nullptr);
	CHECK(show->text().toUTF8() == "Show");

	SECTION("someone else")
	{
		select->setCurrentIndex(1);
		select->changed().emit();
		// Choosing does nothing by itself (WCAG 3.2.2).
		CHECK(app.internalPath() == "/tasks/timeline/from/2026-12-20/days/30");
		show->clicked().emit(Wt::WMouseEvent{});
		CHECK(app.internalPath() ==
		      "/tasks/timeline/person/" + std::to_string(priya->user_id) + "/from/2026-12-20/days/30");
	}
	SECTION("oneself")
	{
		select->setCurrentIndex(2);
		show->clicked().emit(Wt::WMouseEvent{});
		CHECK(app.internalPath() == "/tasks/timeline/mine/from/2026-12-20/days/30");
	}
	SECTION("after the sign-in ended")
	{
		tasks::timeline_view late{fx.db, fx.users, signed_out_actor(), fx.viewer,
		                          fx.options(Wt::WDate{2026, 12, 20}, 30)};
		auto* const          s = with_id<Wt::WComboBox>(late, "timeline-person");
		auto* const          b = with_id<Wt::WPushButton>(late, "timeline-person-show");
		REQUIRE(s != nullptr);
		REQUIRE(b != nullptr);
		s->setCurrentIndex(1);
		b->clicked().emit(Wt::WMouseEvent{});
		CHECK(app.internalPath() == "/tasks/timeline/from/2026-12-20/days/30");
	}
}

TEST_CASE("the caption names the filter")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-caption-filter"};
	const auto       priya = fx.users.create_user("priya", "Priya Shah", auth::role::student, auth::actor::system());
	REQUIRE(priya.has_value());
	dated_task(fx.db, "Mine", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6}, 0, {fx.viewer});
	dated_task(fx.db, "Hers", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6}, 0, {priya->user_id});
	dated_task(fx.db, "Nobody's", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});
	// Undated, hers: counted under her filter only.
	auto undated         = minimal_task("Hers, undated");
	undated.assignee_ids = {priya->user_id};
	fx.db.create_task(undated, 1);

	auto options = fx.options(Wt::WDate{2026, 1, 5});

	SECTION("mine")
	{
		options.spec.filter.who = tasks::timeline_filter::mine;
		tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, options};
		const auto           html = render(view);
		CHECK(html.find(", your tasks") != std::string::npos);
		CHECK(html.find(">Mine<") != std::string::npos);
		CHECK(html.find("Hers") == std::string::npos);
		CHECK(with_id<Wt::WAnchor>(view, "timeline-who-mine")->attributeValue("aria-current") == "page");
		CHECK(html.find("have no dates") == std::string::npos);
	}
	SECTION("unassigned")
	{
		options.spec.filter.who = tasks::timeline_filter::unassigned;
		tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, options};
		const auto           html = render(view);
		CHECK(html.find(", unassigned tasks") != std::string::npos);
		CHECK(html.find("Nobody's") != std::string::npos);
		CHECK(html.find("Hers") == std::string::npos);
	}
	SECTION("a person")
	{
		options.spec.filter = {tasks::timeline_filter::person, priya->user_id};
		tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, options};
		const auto           html = render(view);
		CHECK(html.find(", Priya Shah's tasks") != std::string::npos);
		CHECK(html.find("1 task has no dates and is not shown") != std::string::npos);
		auto* const select = with_id<Wt::WComboBox>(view, "timeline-person");
		REQUIRE(select != nullptr);
		CHECK(select->currentText().toUTF8() == "Priya Shah");
		CHECK(with_id<Wt::WAnchor>(view, "timeline-who-all")->attributeValue("aria-current").empty());
	}
}

TEST_CASE("closing a quick look on a task that left the window focuses Today")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-quick-look"};
	const auto       id = dated_task(fx.db, "Drivetrain", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	CHECK(render(view).find("id=\"timeline-dialog\"") != std::string::npos);

	SECTION("still shown")
	{
		view.open_quick_look_for_test(id);
		REQUIRE(view.quick_look_for_test() != nullptr);
		view.close_dialog_for_test();
		CHECK(view.quick_look_for_test() == nullptr);
		CHECK(view.focus_returned_to_for_test() != "timeline-today");
		CHECK_FALSE(view.focus_returned_to_for_test().empty());
	}
	SECTION("moved out of the window")
	{
		view.open_quick_look_for_test(id);
		REQUIRE(view.quick_look_for_test() != nullptr);

		tasks::update_fields moved;
		moved.title      = "Drivetrain";
		moved.start_date = Wt::WDate{2026, 3, 1};
		moved.end_date   = Wt::WDate{2026, 3, 2};
		REQUIRE(fx.db.update_task(id, moved, fx.db.find_task(id)->version, 1).has_value());

		view.close_dialog_for_test();
		CHECK(view.quick_look_for_test() == nullptr);
		CHECK(view.focus_returned_to_for_test() == "timeline-today");
		CHECK(table_of(render(view)).find("Drivetrain") == std::string::npos);
	}
}

TEST_CASE("archiving from inside the quick look announces it on the timeline and focuses Today")
{
	Wt::Test::WTestEnvironment  env;
	Wt::WApplication            app{env};
	test_support::toast_capture toasts;

	timeline_fixture fx{"timeline-quick-look-archive"};
	const auto       id = dated_task(fx.db, "Drivetrain", Wt::WDate{2026, 1, 5}, Wt::WDate{2026, 1, 6});

	tasks::timeline_view view{fx.db, fx.users, live_actor(), fx.viewer, fx.options(Wt::WDate{2026, 1, 5})};
	view.open_quick_look_for_test(id);
	auto* const editor = view.quick_look_for_test();
	REQUIRE(editor != nullptr);
	editor->press_archive_for_test();

	CHECK(fx.db.find_task(id)->is_archived);
	CHECK(view.quick_look_for_test() == nullptr);
	const auto html = render(view) + test_support::toast_said();
	CHECK(html.find("Drivetrain was archived.") != std::string::npos);
	// Its name left with it, so focus has no link to return to.
	CHECK(table_of(html).find("Drivetrain") == std::string::npos);
	CHECK(view.focus_returned_to_for_test() == "timeline-today");
}
