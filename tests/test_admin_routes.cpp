#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "auth/role.hpp"

// The admin tab bar (layout overhaul spec §7): its order and labels, which
// tab each screen marks current, and the worklist pages' routes.
namespace
{
	// The labels of the tabs a rendered screen carries, in order.
	std::vector<std::string> tab_labels(const std::string& html)
	{
		std::vector<std::string> labels;
		const std::string        marker = "class=\"admin-tab-label\"";
		for(auto at = html.find(marker); at != std::string::npos; at = html.find(marker, at + marker.size()))
		{
			const auto open  = html.find('>', at) + 1;
			const auto close = html.find('<', open);
			labels.push_back(html.substr(open, close - open));
		}
		return labels;
	}

	// The label of the one tab marked aria-current="page", or "" with none,
	// or "(several)" when more than one is.
	std::string current_tab(const std::string& html)
	{
		const std::string marker = "aria-current=\"page\"";
		const auto        nav    = html.find("<nav");
		const auto        end    = html.find("</nav>");
		REQUIRE(nav != std::string::npos);
		const auto bar = html.substr(nav, end - nav);
		const auto at  = bar.find(marker);
		if(at == std::string::npos)
		{
			return {};
		}
		if(bar.find(marker, at + marker.size()) != std::string::npos)
		{
			return "(several)";
		}
		const auto label = bar.find("class=\"admin-tab-label\"", at);
		const auto open  = bar.find('>', label) + 1;
		return bar.substr(open, bar.find('<', open) - open);
	}

	void collect_anchors(Wt::WWidget& root, std::vector<Wt::WAnchor*>& out)
	{
		if(auto* const anchor = dynamic_cast<Wt::WAnchor*>(&root); anchor != nullptr)
		{
			out.push_back(anchor);
		}
		for(auto* const child: root.children())
		{
			if(child != nullptr)
			{
				collect_anchors(*child, out);
			}
		}
	}

	const std::vector<std::string> every_tab{"Overview", "Pages",    "Robots",    "Sponsors", "Events", "Media",
	                                         "People",   "Accounts", "Terminals", "History",  "Inbox"};
} // namespace

TEST_CASE("the tab bar reads Overview through Inbox, in the spec's order", "[admin_routes]")
{
	std::vector<std::string> labels;
	for(const auto& info: admin::admin_screens)
	{
		labels.emplace_back(info.label);
	}
	CHECK(labels == every_tab);

	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	admin::admin_shell         shell{admin::screen::pages, "Pages"};
	CHECK(tab_labels(render(shell)) == every_tab);
}

TEST_CASE("every tab is a page link, so none carries a session id", "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	admin::admin_shell         shell{admin::screen::dashboard, "Site administration"};
	const auto                 html = render(shell);
	CHECK(html.find("wtd=") == std::string::npos);
	CHECK(html.find("href=\"attendance/terminals\"") != std::string::npos);
	CHECK(html.find("href=\"admin/media/people\"") != std::string::npos);
	CHECK(html.find("href=\"admin/accounts\"") != std::string::npos);

	// The link type is what decides it: an InternalPath link renders the same
	// href here, and gains ?wtd= in a session without cookies.
	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(shell, anchors);
	REQUIRE(anchors.size() == every_tab.size());
	for(auto* const anchor: anchors)
	{
		CHECK(anchor->link().type() == Wt::LinkType::Url);
	}
}

TEST_CASE("every admin screen marks its own tab, and only that one", "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"admin-routes"};
	const auto     admin_id = fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	const auto     page_id  = fixture.add_page("frc", true);
	(void)page_id;
	robot_entry robot;
	robot.year       = 2020;
	robot.name       = "Tim";
	robot.slug       = "tim-2020";
	const auto robot_id = fixture.content.add_robot(robot);

	attendance::attendance_db store{fixture.db_path.string()};
	auto                      ctx = fixture.context();
	ctx.attendance                = &store;

	const std::vector<std::pair<std::string, std::string>> cases{
	  {"/admin", "Overview"},
	  {"/admin/worklists/missing", "Overview"},
	  {"/admin/worklists/unlisted", "Overview"},
	  {"/admin/worklists/unused", "Overview"},
	  {"/admin/worklists/needs-input", "Overview"},
	  {"/admin/worklists/problems", "Overview"},
	  {"/admin/pages", "Pages"},
	  {"/admin/pages/frc", "Pages"},
	  {"/admin/robots", "Robots"},
	  {"/admin/robots/" + std::to_string(robot_id), "Robots"},
	  {"/admin/sponsors", "Sponsors"},
	  {"/admin/events", "Events"},
	  {"/admin/media", "Media"},
	  {"/admin/media/tasks", "Media"},
	  {"/admin/media/people", "People"},
	  {"/admin/history", "History"},
	  {"/admin/inbox", "Inbox"},
	  {"/admin/inbox/all", "Inbox"},
	};
	for(const auto& [path, tab]: cases)
	{
		INFO(path);
		const auto screen = admin::render_admin_screen(path, ctx);
		REQUIRE(screen != nullptr);
		CHECK(current_tab(render(*screen)) == tab);
	}

	for(const auto& path: {std::string{"/admin/accounts"}, std::string{"/admin/accounts/new"},
	                       "/admin/accounts/" + std::to_string(admin_id)})
	{
		INFO(path);
		const auto screen = admin::render_accounts_screen(path, ctx);
		REQUIRE(screen != nullptr);
		CHECK(current_tab(render(*screen)) == "Accounts");
	}

	const auto terminals = admin::render_terminals_screen(ctx);
	REQUIRE(terminals != nullptr);
	CHECK(current_tab(render(*terminals)) == "Terminals");
}

TEST_CASE("a coach is not offered the Terminals tab, which would 404 for them", "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"admin-routes-coach"};
	fixture.sign_in_as(auth::role::coach, "coach", "Coach");
	auto ctx = fixture.context();

	const auto screen = admin::render_admin_screen("/admin", ctx);
	REQUIRE(screen != nullptr);
	auto expected = every_tab;
	std::erase(expected, "Terminals");
	CHECK(tab_labels(render(*screen)) == expected);
}

TEST_CASE("an admin is offered every tab", "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"admin-routes-admin"};
	fixture.sign_in_as(auth::role::admin, "boss", "The Boss");
	auto ctx = fixture.context();

	const auto screen = admin::render_admin_screen("/admin", ctx);
	REQUIRE(screen != nullptr);
	CHECK(tab_labels(render(*screen)) == every_tab);
}

TEST_CASE("the worklist pages answer on their exact paths and nowhere else", "[admin_routes]")
{
	for(const auto& info: admin::worklists)
	{
		CHECK(info.path.starts_with("/admin/worklists/"));
		CHECK(admin::worklist_path(info.id) == info.path);
		REQUIRE(admin::find_worklist(info.path) != nullptr);
		CHECK(admin::find_worklist(info.path)->id == info.id);
	}
	CHECK(admin::find_worklist("/admin/worklists") == nullptr);
	CHECK(admin::find_worklist("/admin/worklists/") == nullptr);
	CHECK(admin::find_worklist("/admin/worklists/missing/x") == nullptr);

	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	editor_fixture             fixture{"admin-routes-worklists"};
	auto                       ctx = fixture.context();

	for(const auto& info: admin::worklists)
	{
		INFO(info.path);
		const auto screen = admin::render_admin_screen(std::string{info.path}, ctx);
		REQUIRE(screen != nullptr);
		CHECK(render(*screen).find(">" + std::string{info.title} + "</h1>") != std::string::npos);
	}
	CHECK(admin::render_admin_screen("/admin/worklists", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/worklists/", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/worklists/missing/x", ctx) == nullptr);
	CHECK(admin::render_admin_screen("/admin/worklists/nope", ctx) == nullptr);
	// Terminals is in the tab table but not under /admin: render_admin_screen
	// never answers it (northtown_app's attendance branch does).
	CHECK(admin::render_admin_screen("/attendance/terminals", ctx) == nullptr);
}
