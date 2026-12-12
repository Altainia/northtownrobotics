#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "admin/revocation.hpp"
#include "admin_test_fixture.hpp"
#include "attendance/attendance_db.hpp"
#include "auth/role.hpp"
#include "documents/document_db.hpp"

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

	// The table's order: the top row's screens with the content group, in its
	// row's order, where the Content tab stands.
	const std::vector<std::string> every_tab{"Overview",  "Pages",   "Robots", "Sponsors",  "Events",
	                                         "Photos",    "Media",   "People", "Documents", "Accounts",
	                                         "Terminals", "History", "Inbox"};
	// The top row an admin sees, and the content row under it.
	const std::vector<std::string> top_row{"Overview", "Content", "Accounts", "Terminals", "History", "Inbox"};
	const std::vector<std::string> content_tabs{"Pages",  "Robots", "Sponsors", "Events",
	                                            "Photos", "Media",  "People",   "Documents"};

	std::vector<std::string> both_rows()
	{
		auto labels = top_row;
		labels.insert(labels.end(), content_tabs.begin(), content_tabs.end());
		return labels;
	}
} // namespace

TEST_CASE("the tab bar reads Overview through Inbox, in the spec's order", "[admin_routes]")
{
	std::vector<std::string> labels;
	for(const auto& info: admin::admin_screens)
	{
		labels.emplace_back(info.label);
	}
	CHECK(labels == every_tab);

	std::vector<std::string> content;
	for(const auto& info: admin::admin_screens)
	{
		if(info.group == admin::tab_group::content)
		{
			content.emplace_back(info.label);
		}
	}
	CHECK(content == content_tabs);

	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	admin::admin_shell         shell{admin::screen::pages, "Pages", admin::admin_access::full};
	// The top row, then the content row under it.
	CHECK(tab_labels(render(shell)) == both_rows());
}

TEST_CASE("every tab is a page link, so none carries a session id", "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	admin::admin_shell         shell{admin::screen::people, "Staff and alumni", admin::admin_access::full};
	const auto                 html = render(shell);
	CHECK(html.find("wtd=") == std::string::npos);
	CHECK(html.find("href=\"attendance/terminals\"") != std::string::npos);
	CHECK(html.find("href=\"admin/media/people\"") != std::string::npos);
	CHECK(html.find("href=\"admin/accounts\"") != std::string::npos);

	// The link type is what decides it: an InternalPath link renders the same
	// href here, and gains ?wtd= in a session without cookies.
	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(shell, anchors);
	REQUIRE(anchors.size() == both_rows().size());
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
	robot.year          = 2020;
	robot.name          = "Tim";
	robot.slug          = "tim-2020";
	const auto robot_id = fixture.content.add_robot(robot);

	attendance::attendance_db store{fixture.db_path.string()};
	documents::document_db    documents_store{fixture.db_path.string()};
	auto                      ctx = fixture.context();
	ctx.attendance                = &store;
	ctx.documents                 = &documents_store;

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
	  {"/admin/photos", "Photos"},
	  {"/admin/media/people", "People"},
	  {"/admin/documents", "Documents"},
	  {"/admin/documents/headings/new", "Documents"},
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
	auto expected = top_row;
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
	CHECK(tab_labels(render(*screen)) == top_row);
	const auto robots = admin::render_admin_screen("/admin/robots", ctx);
	REQUIRE(robots != nullptr);
	CHECK(tab_labels(render(*robots)) == both_rows());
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

TEST_CASE("may_open lets a drafter open the shared draft's preview of what they may draft, and nothing longer",
          "[admin_routes]")
{
	using admin::admin_access;
	using admin::may_open;

	for(const auto* path: {"/admin/pages/frc/preview/draft", "/admin/robots/3/preview/draft",
	                       "/admin/sponsors/4/preview/draft", "/admin/events/5/preview/draft"})
	{
		INFO(path);
		CHECK(may_open(admin_access::drafter, path));
		CHECK_FALSE(may_open(admin_access::uploader, path));
		CHECK_FALSE(may_open(admin_access::none, path));
	}
	// The preview of unsaved changes is gone: /preview shows a person's own
	// working copy.
	for(const auto* path:
	    {"/admin/pages/frc/preview/draft/x", "/admin/robots/3/preview/saved", "/admin/pages/frc/preview/unsaved",
	     "/admin/robots/3/preview/unsaved", "/admin/sponsors/4/preview/unsaved", "/admin/events/5/preview/unsaved",
	     "/admin/robots/3/draft", "/admin/pages//preview/draft", "/admin/inbox/3/preview/draft",
	     "/admin/media/preview/draft"})
	{
		INFO(path);
		CHECK_FALSE(may_open(admin_access::drafter, path));
	}
}

TEST_CASE("may_open lets a drafter open robots, sponsors, events and their previews, and nothing else new",
          "[admin_routes]")
{
	using admin::admin_access;
	using admin::may_open;

	for(const auto* path: {"/admin", "/admin/pages", "/admin/pages/frc", "/admin/pages/frc/preview", "/admin/photos",
	                       "/admin/worklists/drafts", "/admin/robots", "/admin/robots/3", "/admin/robots/3/preview",
	                       "/admin/sponsors", "/admin/sponsors/4", "/admin/sponsors/4/preview", "/admin/events",
	                       "/admin/events/5", "/admin/events/5/preview"})
	{
		INFO(path);
		CHECK(may_open(admin_access::drafter, path));
	}
	for(const auto* path: {"/admin/inbox",
	                       "/admin/inbox/all",
	                       "/admin/history",
	                       "/admin/media",
	                       "/admin/media/people",
	                       "/admin/media/people/staff/new",
	                       "/admin/media/people/alumni/new",
	                       "/admin/media/people/staff/0",
	                       "/admin/media/people/alumni/2",
	                       "/admin/media/tasks",
	                       "/admin/accounts",
	                       "/admin/worklists/missing",
	                       "/admin/pages/frc/publish",
	                       "/admin/pages/frc/unpublish",
	                       "/admin/pages/frc/delete",
	                       "/admin/pages/",
	                       "/admin/robots/",
	                       "/admin/robots/3/publish",
	                       "/admin/robots/3/delete",
	                       "/admin/robots//preview",
	                       "/admin/robots/3/preview/x",
	                       "/admin/sponsors/",
	                       "/admin/sponsors/4/unpublish",
	                       "/admin/events/",
	                       "/admin/events/5/delete",
	                       "/admin/robotsx",
	                       "/admin/pagesx/frc"})
	{
		INFO(path);
		CHECK_FALSE(may_open(admin_access::drafter, path));
	}

	CHECK(may_open(admin_access::uploader, "/admin/photos"));
	for(const auto* path:
	    {"/admin", "/admin/pages", "/admin/inbox", "/admin/worklists/drafts", "/admin/media/people/staff/new",
	     "/admin/media/people/alumni/new", "/admin/media/people/staff/0", "/admin/media/people/alumni/2"})
	{
		INFO(path);
		CHECK_FALSE(may_open(admin_access::uploader, path));
	}

	for(const auto* path: {"/admin", "/admin/inbox", "/admin/photos", "/admin/pages/frc/publish", "/admin/history"})
	{
		INFO(path);
		CHECK(may_open(admin_access::full, path));
		CHECK_FALSE(may_open(admin_access::none, path));
	}
}

TEST_CASE("access_of reads the strongest grant", "[admin_routes]")
{
	auth::session_data s;
	CHECK(admin::access_of(s) == admin::admin_access::none);
	s.capabilities = auth::to_set(auth::capability::upload_photos);
	CHECK(admin::access_of(s) == admin::admin_access::uploader);
	s.capabilities |= auth::to_set(auth::capability::draft_content);
	CHECK(admin::access_of(s) == admin::admin_access::drafter);
	s.capabilities |= auth::to_set(auth::capability::administer_site);
	CHECK(admin::access_of(s) == admin::admin_access::full);
}

TEST_CASE("the write refusals follow the grants", "[admin_routes]")
{
	auth::session_data s;
	CHECK_FALSE(admin::draft_write_refusal(s, "saved").empty());
	CHECK_FALSE(admin::publish_refusal(s, "published").empty());
	CHECK_FALSE(admin::upload_refusal(s, "uploaded").empty());

	s.capabilities = auth::to_set(auth::capability::upload_photos);
	CHECK(admin::upload_refusal(s, "uploaded").empty());
	CHECK_FALSE(admin::draft_write_refusal(s, "saved").empty());

	s.capabilities = auth::to_set(auth::capability::draft_content);
	CHECK(admin::draft_write_refusal(s, "saved").empty());
	CHECK(admin::upload_refusal(s, "uploaded").empty());
	CHECK_FALSE(admin::publish_refusal(s, "published").empty());
	CHECK(admin::publish_refusal(s, "published").find("Nothing was published: you are no longer permitted to") == 0);

	s.capabilities = auth::to_set(auth::capability::administer_site);
	CHECK(admin::draft_write_refusal(s, "saved").empty());
	CHECK(admin::publish_refusal(s, "published").empty());
	CHECK(admin::upload_refusal(s, "uploaded").empty());
}

TEST_CASE(
  "a drafter's tab bar shows Overview and Content, and Pages, Robots, Sponsors, Events and Photos inside it",
  "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"admin-routes-drafter"};
	fixture.sign_in_as(auth::role::student, "drafter", "Drafter");
	fixture.session.capabilities =
	  auth::to_set(auth::capability::draft_content) | auth::to_set(auth::capability::upload_photos);
	// A contact store that cannot be read would throw if it were asked.
	auto ctx = fixture.context();

	for(const auto* path: {"/admin", "/admin/pages", "/admin/robots", "/admin/sponsors", "/admin/events",
	                       "/admin/photos", "/admin/worklists/drafts"})
	{
		INFO(path);
		const auto screen = admin::render_admin_screen(path, ctx);
		REQUIRE(screen != nullptr);
		const auto html = render(*screen);
		const bool content_shown =
		  std::string_view{path} != "/admin" && std::string_view{path} != "/admin/worklists/drafts";
		CHECK(tab_labels(html) == (content_shown ? std::vector<std::string>{"Overview", "Content", "Pages", "Robots",
		                                                                    "Sponsors", "Events", "Photos"}
		                                         : std::vector<std::string>{"Overview", "Content"}));
		CHECK(html.find("admin-nav-count") == std::string::npos);
	}
	const auto overview = admin::render_admin_screen("/admin", ctx);
	CHECK(render(*overview).find("No drafts are waiting for review.") != std::string::npos);
}

TEST_CASE("an uploader's tab bar is Content, and Photos under it", "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"admin-routes-uploader"};
	fixture.sign_in_as(auth::role::student, "uploader", "Uploader");
	fixture.session.capabilities = auth::to_set(auth::capability::upload_photos);
	auto ctx                     = fixture.context();

	const auto screen = admin::render_admin_screen("/admin/photos", ctx);
	REQUIRE(screen != nullptr);
	const auto html = render(*screen);
	CHECK(tab_labels(html) == std::vector<std::string>{"Content", "Photos"});
	CHECK(current_tab(html) == "Photos");
	CHECK(html.find(">Photos</h1>") != std::string::npos);
}

TEST_CASE("a coach's content row has Photos between Events and Media", "[admin_routes]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fixture{"admin-routes-coach-photos"};
	fixture.sign_in_as(auth::role::coach, "coach", "Coach");
	auto       ctx    = fixture.context();
	const auto screen = admin::render_admin_screen("/admin/media", ctx);
	REQUIRE(screen != nullptr);
	const auto labels = tab_labels(render(*screen));
	const auto photos = std::ranges::find(labels, "Photos");
	REQUIRE(photos != labels.end());
	REQUIRE(photos + 1 != labels.end());
	CHECK(*(photos - 1) == "Events");
	CHECK(*(photos + 1) == "Media");
}

TEST_CASE("the Documents tab is administer_site's alone, and last in the Content row", "[admin_routes]")
{
	using admin::admin_access;
	using admin::may_open;

	const auto path = admin::path_for(admin::screen::documents);
	CHECK(path == "/admin/documents");
	CHECK(admin::group_of(admin::screen::documents) == admin::tab_group::content);
	CHECK(may_open(admin_access::full, path));
	for(const auto access: {admin_access::drafter, admin_access::uploader, admin_access::none})
	{
		CHECK_FALSE(may_open(access, path));
		for(const auto* under: {"/admin/documents/headings/new", "/admin/documents/headings/1",
		                        "/admin/documents/headings/1/delete", "/admin/documents/1/delete"})
		{
			INFO(under);
			CHECK_FALSE(may_open(access, under));
		}
	}

	// The last of the content screens, in the table's order.
	const admin::screen_info* last = nullptr;
	for(const auto& info: admin::admin_screens)
	{
		if(info.group == admin::tab_group::content)
		{
			last = &info;
		}
	}
	REQUIRE(last != nullptr);
	CHECK(last->id == admin::screen::documents);

	// A student never reaches the admin frame at all.
	auth::session_data student;
	student.logged_in    = true;
	student.user_role    = auth::role::student;
	student.capabilities = auth::capabilities_for(auth::role::student);
	CHECK_FALSE(may_open(admin::access_of(student), path));
}

TEST_CASE("may_open lets a drafter open an album photo's own page, in its one spelling", "[admin_routes]")
{
	using admin::admin_access;
	using admin::may_open;

	for(const auto* path:
	    {"/admin/pages/frc/album/12/3", "/admin/pages/frc/album/new-1/1", "/admin/robots/7/album/2"})
	{
		INFO(path);
		CHECK(may_open(admin_access::drafter, path));
		CHECK_FALSE(may_open(admin_access::uploader, path));
		CHECK_FALSE(may_open(admin_access::none, path));
	}
	for(const auto* path:
	    {"/admin/pages/frc/album/12", "/admin/pages/frc/album/12/3/x", "/admin/pages/frc/album/12/0",
	     "/admin/pages/frc/album/12/03", "/admin/pages/frc/album/x/3", "/admin/pages/frc/album/new-/3",
	     "/admin/pages/frc/album/new-0/3", "/admin/pages/frc/album/012/3", "/admin/pages/frc/album//3",
	     "/admin/pages//album/12/3", "/admin/robots/7/album/0", "/admin/robots/7/album/x", "/admin/robots/7/album",
	     "/admin/robots/7/album/2/x", "/admin/robots/7/album/12/3", "/admin/sponsors/4/album/1",
	     "/admin/events/5/album/1"})
	{
		INFO(path);
		CHECK_FALSE(may_open(admin_access::drafter, path));
	}
}

TEST_CASE("an album photo's page path reads back as what it was built from", "[admin_routes]")
{
	CHECK(admin::page_album_photo_path("frc", "12", 3) == "/admin/pages/frc/album/12/3");
	CHECK(admin::page_album_photo_path("frc", "new-1", 1) == "/admin/pages/frc/album/new-1/1");
	CHECK(admin::robot_album_photo_path(7, 2) == "/admin/robots/7/album/2");

	const auto page = admin::parse_album_photo("12/3", true);
	REQUIRE(page.has_value());
	CHECK(page->section == "12");
	CHECK(page->n == 3);
	const auto added = admin::parse_album_photo("new-2/10", true);
	REQUIRE(added.has_value());
	CHECK(added->section == "new-2");
	CHECK(added->n == 10);
	const auto robot = admin::parse_album_photo("4", false);
	REQUIRE(robot.has_value());
	CHECK(robot->section.empty());
	CHECK(robot->n == 4);
	for(const auto* bad: {"", "0", "x", "12/", "/3", "12/3/4", "12/99999999999999999999", "new-1"})
	{
		INFO(bad);
		CHECK_FALSE(admin::parse_album_photo(bad, true).has_value());
	}
	for(const auto* bad: {"", "0", "04", "1/2", "-1", "99999999999999999999"})
	{
		INFO(bad);
		CHECK_FALSE(admin::parse_album_photo(bad, false).has_value());
	}
}

TEST_CASE("may_open lets a drafter open a page's editor with a section open, in its one spelling",
          "[admin_routes]")
{
	using admin::admin_access;
	using admin::may_open;

	CHECK(admin::page_open_section_path("frc", "12") == "/admin/pages/frc/open/12");
	CHECK(admin::page_open_section_path("frc", "new-1") == "/admin/pages/frc/open/new-1");
	for(const auto* path: {"/admin/pages/frc/open/12", "/admin/pages/frc/open/new-1"})
	{
		INFO(path);
		CHECK(may_open(admin_access::drafter, path));
		CHECK(may_open(admin_access::full, path));
		CHECK_FALSE(may_open(admin_access::uploader, path));
		CHECK_FALSE(may_open(admin_access::none, path));
	}
	for(const auto* path: {"/admin/pages/frc/open", "/admin/pages/frc/open/", "/admin/pages/frc/open/0",
	                       "/admin/pages/frc/open/012", "/admin/pages/frc/open/x", "/admin/pages/frc/open/new-",
	                       "/admin/pages/frc/open/new-0", "/admin/pages/frc/open/12/x", "/admin/pages//open/12",
	                       "/admin/robots/7/open/1", "/admin/sponsors/4/open/1"})
	{
		INFO(path);
		CHECK_FALSE(may_open(admin_access::drafter, path));
	}
}
