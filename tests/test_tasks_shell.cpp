#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <chrono>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "admin_test_fixture.hpp"
#include "auth/role.hpp"
#include "tasks/archive_form.hpp"
#include "tasks/tasks_routes.hpp"
#include "tasks/tasks_shell.hpp"
#include "actor_check_fixture.hpp"
#include "tasks_test_fixture.hpp"
#include "md_toolbar_check.hpp"

// render_tasks_screen's own coverage: routing (which /tasks paths answer,
// and which return nullptr — the site's 404) and the one capability gate it
// owns itself, the settings screen. tasks_shell.cpp:92-100's comment records
// why this file exists at all: a dangling render_context capture there was a
// Critical, caught only under ASAN. A plain Catch2 fixture like this one
// canNOT reliably reproduce that — stack reuse across two constructions is
// nondeterministic, so a passing run here proves nothing about that class of
// bug either way. What it DOES pin: which screen answers which path, and
// that a member who may not manage settings gets the site's 404 (never a
// rendered screen with the wrong permissions baked in) and no link inviting
// them to the URL that 404s. The lifetime class stays Task 11's e2e — saving
// twice across real request boundaries — and ASAN.
//
// render() itself comes from admin_test_fixture.hpp, not redefined here —
// it already provides the same htmlText() dump every other admin-side test
// file in this suite uses.

TEST_CASE("the board screen resolves at /tasks")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-board"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	const auto widget = tasks::render_tasks_screen("/tasks", fx.context());
	CHECK(widget != nullptr);
}

TEST_CASE("the timeline screen resolves at /tasks/timeline")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-timeline"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	const auto widget = tasks::render_tasks_screen("/tasks/timeline", fx.context());
	CHECK(widget != nullptr);
}

TEST_CASE("a timeline path names its view, and any other spelling is the 404")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-timeline-paths"};
	fx.sign_in_as(auth::role::student, "viewer", "Viewer Vee");
	const auto priya = fx.users.create_user("priya", "Priya Shah", auth::role::student, auth::actor::system());
	REQUIRE(priya.has_value());
	const auto parent = fx.users.create_user("pat", "Pat Parent", auth::role::parent, auth::actor::system());
	REQUIRE(parent.has_value());

	SECTION("a person who is not on the board is the 404")
	{
		CHECK(tasks::render_tasks_screen("/tasks/timeline/person/" + std::to_string(parent->user_id), fx.context()) ==
		      nullptr);
		CHECK(tasks::render_tasks_screen("/tasks/timeline/person/987654", fx.context()) == nullptr);
	}
	SECTION("a board user renders, named in the caption")
	{
		const auto widget =
		  tasks::render_tasks_screen("/tasks/timeline/person/" + std::to_string(priya->user_id), fx.context());
		REQUIRE(widget != nullptr);
		const auto html = render(*widget);
		CHECK(html.find("Priya Shah's tasks") != std::string::npos);
		// The Timeline tab is current on every timeline path.
		auto* const tab = dynamic_cast<Wt::WAnchor*>(widget->findById("tasks-tab-timeline"));
		REQUIRE(tab != nullptr);
		CHECK(tab->attributeValue("aria-current") == "page");
	}
	SECTION("the default spelled out is the 404")
	{
		CHECK(tasks::render_tasks_screen("/tasks/timeline/days/14", fx.context()) == nullptr);
		CHECK(tasks::render_tasks_screen("/tasks/timeline/later", fx.context()) == nullptr);
	}
	SECTION("a window renders")
	{
		const auto widget = tasks::render_tasks_screen("/tasks/timeline/from/2026-11-23/days/30", fx.context());
		REQUIRE(widget != nullptr);
		CHECK(render(*widget).find("Timeline, November 23 to December 22, 2026") != std::string::npos);
	}
}

namespace
{
	void collect_anchors(Wt::WWidget& root, std::vector<Wt::WAnchor*>& out)
	{
		if(auto* const a = dynamic_cast<Wt::WAnchor*>(&root))
		{
			out.push_back(a);
		}
		for(auto* const child: root.children())
		{
			if(child != nullptr)
			{
				collect_anchors(*child, out);
			}
		}
	}
} // namespace

TEST_CASE("the notifications page has h1 Notifications and no tasks sub-nav")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-notifications"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	const auto widget = tasks::render_notifications_screen("/notifications", fx.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(html.find("You have no unread notifications.") != std::string::npos);
	// One h1, the page's own, and nothing of the task board's frame.
	auto* const heading = dynamic_cast<Wt::WText*>(widget->findById("notifications-heading"));
	REQUIRE(heading != nullptr);
	CHECK(heading->htmlTagName() == "h1");
	CHECK(heading->text().toUTF8() == "Notifications");
	CHECK(html.find("<h1") == html.rfind("<h1"));
	CHECK(html.find("tasks-nav") == std::string::npos);
	CHECK(html.find("tasks-tab-") == std::string::npos);
	CHECK(html.find("Task board sections") == std::string::npos);

	// The old address is not a tasks screen: the app redirects it before
	// ever asking render_tasks_screen.
	CHECK(tasks::render_tasks_screen("/tasks/notifications", fx.context()) == nullptr);
	CHECK(tasks::render_tasks_screen("/tasks/notifications/before/42", fx.context()) == nullptr);
	CHECK(tasks::render_notifications_screen("/notificationsx", fx.context()) == nullptr);
	CHECK(tasks::render_notifications_screen("/notifications/", fx.context()) == nullptr);
}

TEST_CASE("the tasks sub-nav is Board, Timeline, Archive, Settings with no unread count")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-notifications-count"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Chassis mount";
	fields.status = tasks::status::todo;
	const auto id = fx.tasks_store.create_task(fields, 7);
	fx.tasks_store.set_watching(1, id, true);
	REQUIRE(fx.tasks_store.post_comment(id, 7, "starting on this", {}) != 0);
	REQUIRE(fx.tasks_store.unread_count(1) == 1);

	const auto widget = tasks::render_tasks_screen("/tasks", fx.context());
	REQUIRE(widget != nullptr);
	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(*widget, anchors);
	std::vector<std::string> tabs;
	for(auto* const a: anchors)
	{
		if(a->id().starts_with("tasks-tab-"))
		{
			tabs.push_back(a->id() + "=" + a->text().toUTF8());
		}
	}
	// The unread count lives only on the bell now.
	CHECK(tabs == std::vector<std::string>{"tasks-tab-board=Board", "tasks-tab-timeline=Timeline",
	                                       "tasks-tab-archive=Archive", "tasks-tab-settings=Settings"});
	CHECK(render(*widget).find("unread)") == std::string::npos);
}


TEST_CASE("the sub-nav's links are page links, never this tab's session")
{
	// Without cookies an InternalPath link carries ?wtd=, and the tab a
	// person opens it in is refused with a 403.
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture fx{"tasks-shell-page-links"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	const auto widget = tasks::render_tasks_screen("/tasks", fx.context());
	REQUIRE(widget != nullptr);
	std::vector<Wt::WAnchor*> anchors;
	collect_anchors(*widget, anchors);

	int checked = 0;
	for(const auto& info: tasks::tasks_screens)
	{
		const std::string path{info.path};
		CAPTURE(path);
		for(auto* const a: anchors)
		{
			if(a->attributeValue("data-label").empty())
			{
				continue; // not a sub-nav tab
			}
			if(a->link().internalPath() == path ||
			   (a->link().type() == Wt::LinkType::Url && a->link().url() == app.bookmarkUrl(path)))
			{
				CHECK(a->link().type() == Wt::LinkType::Url);
				CHECK(a->link().url() == app.bookmarkUrl(path));
				++checked;
			}
		}
	}
	CHECK(checked >= 3);
}

TEST_CASE("the settings screen resolves for a viewer who holds manage_tasks")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-settings-manager"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	const auto widget = tasks::render_tasks_screen("/tasks/settings", fx.context());
	CHECK(widget != nullptr);
}

TEST_CASE("a numeric id resolves to the task editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-numeric-id"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Machine the standoffs";
	fields.status = tasks::status::todo;
	const auto id = fx.tasks_store.create_task(fields, fx.session.user_id);

	const auto widget = tasks::render_tasks_screen("/tasks/" + std::to_string(id), fx.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Machine the standoffs") != std::string::npos);
}

TEST_CASE("an unknown task id is the site's 404, not an empty editor")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-unknown-id"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	CHECK(tasks::render_tasks_screen("/tasks/999999", fx.context()) == nullptr);
}

TEST_CASE("an unrecognised path under /tasks is the site's 404")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-bad-path"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	CHECK(tasks::render_tasks_screen("/tasks/settings-oops", fx.context()) == nullptr);
}

// The settings screen's own capability gate — find_screen()'s
// requires_manage marks the URL, but tasks_shell.cpp's comment on the
// settings branch is explicit that the sub-nav hiding the link is not what
// refuses the URL; permissions_for's manage_settings, re-derived here from
// ctx.session.capabilities, is what actually does.
TEST_CASE("the settings screen is the site's 404 for a member who may not manage settings")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-settings-member"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	CHECK(tasks::render_tasks_screen("/tasks/settings", fx.context()) == nullptr);
}

TEST_CASE("the sub-nav omits Settings for a member who may not manage settings")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-subnav-member"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	const auto widget = tasks::render_tasks_screen("/tasks", fx.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Settings") == std::string::npos);
}

TEST_CASE("the sub-nav includes Settings for a viewer who holds manage_tasks")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-subnav-manager"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	const auto widget = tasks::render_tasks_screen("/tasks", fx.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Settings") != std::string::npos);
}

TEST_CASE("the archive screen resolves at /tasks/archive and renders its empty state")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-archive"};
	fx.session.logged_in = true;
	fx.session.user_id   = 1;
	// A student, deliberately: archiving is a coach's write, reading the
	// archive is not. Note what this does NOT pin — render_tasks_screen
	// gates the settings screen with its own explicit check rather than off
	// requires_manage, so this case still resolves even if that flag were
	// flipped. The flag itself (which is what the shell's sub-nav filters
	// on) is pinned in test_tasks_routing.cpp; confirmed by mutation.
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	const auto widget = tasks::render_tasks_screen("/tasks/archive", fx.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("No tasks have been archived.") != std::string::npos);
}

TEST_CASE("the archive screen lists what has been archived")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-archive-populated"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Retired jig";
	fields.status = tasks::status::todo;
	const auto id = fx.tasks_store.create_task(fields, 1);
	REQUIRE(fx.tasks_store.archive_task(id, fx.tasks_store.find_task(id).value().version, 1).has_value());

	const auto widget = tasks::render_tasks_screen("/tasks/archive", fx.context());
	REQUIRE(widget != nullptr);
	CHECK(render(*widget).find("Retired jig") != std::string::npos);
}

TEST_CASE("/tasks/archive/find/<q> renders the archive")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-archive-find"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	for(const std::string path:
	    {"/tasks/archive/find/wheels", "/tasks/archive/find/a/b", "/tasks/archive/find/O?Brien"})
	{
		CAPTURE(path);
		const auto widget = tasks::render_tasks_screen(path, fx.context());
		REQUIRE(widget != nullptr);
		CHECK(render(*widget).find("archive-heading") != std::string::npos);
	}
}

TEST_CASE("/tasks/archive/<anything else> is the 404")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-archive-404"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	for(const std::string path: {"/tasks/archive/", "/tasks/archive/x", "/tasks/archive/find",
	                             "/tasks/archive/find/", "/tasks/archive/find/ x", "/tasks/archive/find/a  b"})
	{
		CAPTURE(path);
		CHECK(tasks::render_tasks_screen(path, fx.context()) == nullptr);
	}
}

// ── Board filters and /tasks/new (layout overhaul, goal 1) ─────────────────

TEST_CASE("each board filter path renders the board")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-filters"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	for(const std::string path:
	    {"/tasks/mine", "/tasks/unassigned", "/tasks/type/3", "/tasks/mine/type/3", "/tasks/unassigned/type/3"})
	{
		CAPTURE(path);
		const auto widget = tasks::render_tasks_screen(path, fx.context());
		REQUIRE(widget != nullptr);
		CHECK(render(*widget).find("board-columns") != std::string::npos);
	}
}

TEST_CASE("a board search path renders the board, and a misspelt one is the 404")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-board-find"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	for(const std::string path:
	    {"/tasks/find/wheels", "/tasks/mine/find/zip ties", "/tasks/unassigned/type/3/find/a/b", "/tasks/find/#12"})
	{
		CAPTURE(path);
		const auto widget = tasks::render_tasks_screen(path, fx.context());
		REQUIRE(widget != nullptr);
		CHECK(render(*widget).find("board-columns") != std::string::npos);
	}
	for(const std::string path:
	    {"/tasks/find", "/tasks/find/", "/tasks/find/ x", "/tasks/find/x ", "/tasks/find/a  b", "/tasks/mine/find"})
	{
		CAPTURE(path);
		CHECK(tasks::render_tasks_screen(path, fx.context()) == nullptr);
	}
}

TEST_CASE("an unknown segment under a filter is the site's 404")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-filter-404"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	for(const std::string path: {"/tasks/mine/extra", "/tasks/type/x", "/tasks/type/3/mine", "/tasks/all",
	                             "/tasks/new/blocked", "/tasks/new/"})
	{
		CAPTURE(path);
		CHECK(tasks::render_tasks_screen(path, fx.context()) == nullptr);
	}
}

TEST_CASE("/tasks/new is the new-task page for someone who may create tasks")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-new"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	const auto widget = tasks::render_tasks_screen("/tasks/new/review", fx.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("New task") != std::string::npos);
	CHECK(html.find("Create and open") != std::string::npos);
	CHECK(html.find("Back to the board") != std::string::npos);
}

TEST_CASE("/tasks/new is the site's 404 for a member who may not create tasks")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-new-404"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	CHECK(tasks::render_tasks_screen("/tasks/new", fx.context()) == nullptr);
	CHECK(tasks::render_tasks_screen("/tasks/new/done", fx.context()) == nullptr);
}

TEST_CASE("/tasks/<id>/copy is the copy page for someone who may create tasks")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture fx{"tasks-shell-copy"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Pack the crate";
	const auto id = fx.tasks_store.create_task(fields, fx.session.user_id);

	const auto widget = tasks::render_tasks_screen(tasks::copy_task_path(id), fx.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find(">Copy this task<") != std::string::npos);
	CHECK(html.find("id=\"copy-title\"") != std::string::npos);
	CHECK(html.find("value=\"Copy of Pack the crate\"") != std::string::npos);
	CHECK(html.find("Back to Pack the crate") != std::string::npos);
	CHECK(html.find("id=\"copy-create\"") != std::string::npos);
}

TEST_CASE("/tasks/<id>/copy is the 404 for a member without create_tasks, a missing task, a review task, and any "
          "path under it")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-copy-404"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Pack the crate";
	const auto id = fx.tasks_store.create_task(fields, fx.session.user_id);
	const auto review =
	  fx.tasks_store.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(review.has_value());

	CHECK(tasks::render_tasks_screen(tasks::copy_task_path(id), fx.context()) != nullptr);
	CHECK(tasks::render_tasks_screen("/tasks/999999/copy", fx.context()) == nullptr);
	CHECK(tasks::render_tasks_screen(tasks::copy_task_path(review->id), fx.context()) == nullptr);
	CHECK(tasks::render_tasks_screen(tasks::copy_task_path(id) + "/", fx.context()) == nullptr);
	CHECK(tasks::render_tasks_screen(tasks::copy_task_path(id) + "/x", fx.context()) == nullptr);

	fx.session.capabilities = auth::capabilities_for(auth::role::student);
	CHECK(tasks::render_tasks_screen(tasks::copy_task_path(id), fx.context()) == nullptr);
}

// ── The task page and its archive page (layout overhaul, goal 3) ──────────

TEST_CASE("the task page's one h1 is the task's title, not a shell heading")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-task-heading"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Machine the standoffs";
	const auto id = fx.tasks_store.create_task(fields, fx.session.user_id);

	const auto widget = tasks::render_tasks_screen("/tasks/" + std::to_string(id), fx.context());
	REQUIRE(widget != nullptr);
	const auto html  = render(*widget);
	const auto first = html.find("<h1");
	REQUIRE(first != std::string::npos);
	CHECK(html.find("<h1", first + 1) == std::string::npos);
	CHECK(html.find("Machine the standoffs", first) < html.find("</h1>", first));
}

TEST_CASE("/tasks/<id>/archive is the archive popup as a page, for a viewer who may archive")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture fx{"tasks-shell-archive-page"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Retired jig";
	const auto id = fx.tasks_store.create_task(fields, fx.session.user_id);

	const auto widget = tasks::render_tasks_screen("/tasks/" + std::to_string(id) + "/archive", fx.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find("Archive this task?") != std::string::npos);
	CHECK(html.find("id=\"archive-reason\"") != std::string::npos);
	CHECK(html.find("id=\"archive-confirm\"") != std::string::npos);

	CHECK(tasks::render_tasks_screen("/tasks/999999/archive", fx.context()) == nullptr);
}

TEST_CASE("the archive reason's roster attribute holds display names only and leaves out the viewer")
{
	// The reason is posted as a comment, so it suggests the same names the
	// comment box does (mention_suggest.js): display names, no usernames, not
	// the viewer's, and nobody without use_task_board.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-archive-roster"};
	const auto coach = fx.users.create_user("coach_login", "Cass Reyes", auth::role::coach, auth::actor::system());
	const auto alex = fx.users.create_user("asmith_login", "Alex Smith", auth::role::student, auth::actor::system());
	const auto pat  = fx.users.create_user("pat_login", "Pat Parent", auth::role::parent, auth::actor::system());
	REQUIRE((coach.has_value() && alex.has_value() && pat.has_value()));
	fx.session.logged_in    = true;
	fx.session.user_id      = coach->user_id;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);

	tasks::create_fields fields;
	fields.title  = "Retired jig";
	const auto id = fx.tasks_store.create_task(fields, fx.session.user_id);

	const auto widget = tasks::render_tasks_screen("/tasks/" + std::to_string(id) + "/archive", fx.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	CHECK(html.find(R"(data-mention-roster="[&#34;Alex Smith&#34;]")") != std::string::npos);
	CHECK(html.find("_login") == std::string::npos);
}

TEST_CASE("/tasks/<id>/archive is the site's 404 for a member who may not archive")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-archive-page-member"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	tasks::create_fields fields;
	fields.title  = "Retired jig";
	const auto id = fx.tasks_store.create_task(fields, 1);

	CHECK(tasks::render_tasks_screen("/tasks/" + std::to_string(id) + "/archive", fx.context()) == nullptr);
}

TEST_CASE("the archive page archives with its reason, and a stale press asks again")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture       fx{"tasks-shell-archive-page-confirm"};
	tasks::create_fields fields;
	fields.title    = "Retired jig";
	const auto id   = fx.tasks_store.create_task(fields, 1);
	const auto held = auth::capabilities_for(auth::role::coach);

	tasks::archive_task_page page{fx.tasks_store,    fx.users, id,
	                              fixed_actor(held), 1,        "https://northtownrobotics.com"};
	{
		// The reason is posted as a comment, so it is written as one: the
		// Markdown toolbar (ui::md_editor).
		std::stringstream out;
		page.htmlText(out);
		test_support::check_md_toolbar(out.str(), "archive-reason", "archive-reason");
	}

	tasks::update_fields theirs;
	theirs.title = "Retired jig, renamed";
	REQUIRE(fx.tasks_store.update_task(id, theirs, fx.tasks_store.find_task(id)->version, 2).has_value());

	page.set_reason_for_test("Superseded.");
	page.confirm_for_test();
	CHECK_FALSE(fx.tasks_store.find_task(id)->is_archived);
	CHECK(page.summary_for_test().find("someone else") != std::string::npos);

	page.confirm_for_test();
	CHECK(fx.tasks_store.find_task(id)->is_archived);
	REQUIRE(fx.tasks_store.comments_for(id).size() == 1);
	CHECK(fx.tasks_store.comments_for(id).front().body == "Superseded.");
}

TEST_CASE("the archive page refuses a review task: it moves with its draft")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture fx{"tasks-shell-archive-review"};
	const auto     made =
	  fx.tasks_store.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(made.has_value());
	const auto held = auth::capabilities_for(auth::role::coach);

	tasks::archive_task_page page{fx.tasks_store,    fx.users, made->id,
	                              fixed_actor(held), 1,        "https://northtownrobotics.com"};
	page.confirm_for_test();
	CHECK_FALSE(fx.tasks_store.find_task(made->id)->is_archived);
	CHECK(page.summary_for_test() == "This review moves with its draft.");
}

TEST_CASE("an older page of notifications resolves; a malformed one is the 404")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-notifications-before"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);

	const auto widget = tasks::render_notifications_screen("/notifications/before/42", fx.context());
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);
	INFO(html);
	CHECK(html.find("notifications-heading") != std::string::npos);
	CHECK(html.find("tasks-nav") == std::string::npos);

	CHECK(tasks::render_notifications_screen("/notifications/before/0", fx.context()) == nullptr);
	CHECK(tasks::render_notifications_screen("/notifications/before/x", fx.context()) == nullptr);
	CHECK(tasks::render_notifications_screen("/notifications/before/42/", fx.context()) == nullptr);
}

namespace
{
	// Two comment notifications for `viewer` on one task, one on another,
	// all by someone else (7), so nothing is the viewer's own action.
	struct two_and_one
	{
		long long a{0};
		long long b{0};
	};

	two_and_one two_on_a_one_on_b(tasks::task_db& db, long long viewer = 1)
	{
		tasks::create_fields fields;
		fields.status = tasks::status::todo;
		fields.title  = "Chassis mount";
		const auto a  = db.create_task(fields, 7);
		fields.title  = "Intake roller";
		const auto b  = db.create_task(fields, 7);
		db.set_watching(viewer, a, true);
		db.set_watching(viewer, b, true);
		REQUIRE(db.post_comment(a, 7, "starting on this", {}) != 0);
		REQUIRE(db.post_comment(a, 7, "half done", {}) != 0);
		REQUIRE(db.post_comment(b, 7, "ordered rollers", {}) != 0);
		REQUIRE(db.unread_count(viewer) == 3);
		return {a, b};
	}

	void collect_buttons(Wt::WWidget& root, std::vector<Wt::WPushButton*>& out)
	{
		if(auto* const b = dynamic_cast<Wt::WPushButton*>(&root))
		{
			out.push_back(b);
		}
		for(auto* const child: root.children())
		{
			if(child != nullptr)
			{
				collect_buttons(*child, out);
			}
		}
	}
} // namespace

TEST_CASE("rendering a task page marks the viewer's rows on it read and refreshes the bell")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-task-viewed"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::coach);
	const auto tasks        = two_on_a_one_on_b(fx.tasks_store);

	const auto widget = tasks::render_tasks_screen("/tasks/" + std::to_string(tasks.a), fx.context());
	REQUIRE(widget != nullptr);
	CHECK(fx.tasks_store.unread_count(1) == 1);
	// northtown_app::handle_path refreshes the bell BEFORE it dispatches to
	// this render (notification_badge::set_authorized), so the mark has to
	// refresh it again itself.
	CHECK(fx.notification_refreshes == 1);

	// B's row is untouched; a second view of A changes nothing and asks the
	// bell for nothing.
	const auto again = tasks::render_tasks_screen("/tasks/" + std::to_string(tasks.a), fx.context());
	REQUIRE(again != nullptr);
	CHECK(fx.tasks_store.unread_count(1) == 1);
	CHECK(fx.notification_refreshes == 1);
}

TEST_CASE("a task page without JavaScript marks the same rows")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture fx{"tasks-shell-task-viewed-plain"};
	fx.session.logged_in    = true;
	fx.session.user_id      = 1;
	fx.session.capabilities = auth::capabilities_for(auth::role::student);
	const auto tasks        = two_on_a_one_on_b(fx.tasks_store);

	const auto widget = tasks::render_tasks_screen("/tasks/" + std::to_string(tasks.b), fx.context());
	REQUIRE(widget != nullptr);
	CHECK(fx.tasks_store.unread_count(1) == 2);
}

TEST_CASE("a notifications-page mark refreshes the bell")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-notifications-mark"};
	// A real sign-in: the mark re-checks it (ui::make_actor_check) and a
	// session invented by hand reads as signed out.
	const auto viewer = fx.sign_in_as(auth::role::student, "sam", "Sam Rivera");
	two_on_a_one_on_b(fx.tasks_store, viewer);
	const auto rows = fx.tasks_store.notifications_for(viewer, false, 0, 0);
	REQUIRE(rows.size() == 3);

	const auto widget = tasks::render_notifications_screen("/notifications", fx.context());
	REQUIRE(widget != nullptr);

	std::vector<Wt::WPushButton*> buttons;
	collect_buttons(*widget, buttons);
	const auto mark = std::ranges::find_if(
	  buttons, [&](auto* b) { return b->id() == "notification-mark-" + std::to_string(rows[0].id); });
	REQUIRE(mark != buttons.end());
	(*mark)->clicked().emit(Wt::WMouseEvent{});

	CHECK(fx.tasks_store.unread_count(viewer) == 2);
	CHECK(fx.notification_refreshes == 1);
}

TEST_CASE("a comment path names a task, a submission and a change, and nothing else")
{
	const auto ok = tasks::task_comment_route_from("/tasks/12/comment/3/section-4-body");
	REQUIRE(ok.has_value());
	CHECK(ok->task_id == 12);
	CHECK(ok->number == 3);
	CHECK(ok->change == "section-4-body");
	CHECK(tasks::task_comment_route_from("/tasks/12/comment/3/robot-gallery-album-0a1b_2f.x").has_value());
	for(const auto* bad:
	    {"/tasks/12/comment/3/", "/tasks/12/comment/3", "/tasks/12/comment//a", "/tasks/12/comment/0/a",
	     "/tasks/12/comment/x/a", "/tasks/x/comment/3/a", "/tasks/0/comment/3/a", "/tasks/12/comment/3/a/b",
	     "/tasks/12/comment/3/a%20b", "/tasks/12/comments/3/a", "/tasks/12/comment/-1/a", "/tasks/12/comment/3/a b"})
	{
		INFO(bad);
		CHECK_FALSE(tasks::task_comment_route_from(bad).has_value());
	}
	CHECK(tasks::task_comment_path(12, 3, "section-4-body") == "/tasks/12/comment/3/section-4-body");
}

TEST_CASE("a review task's comment path draws the page with the quote in the box")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	editor_fixture fx{"tasks-shell-comment-prefill"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto review = tasks::review_of{"page", 12};
	const auto made   = fx.tasks_store.submit_review(review, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(made.has_value());
	const auto plain = fx.tasks_store.create_task(minimal_task("Mount the chassis"), 1);

	std::vector<std::string>     asked;
	const tasks::comment_prefill prefill = [&](const tasks::review_of& of, int number,
	                                           const std::string& change) -> std::optional<std::string> {
		asked.push_back(of.kind + ":" + std::to_string(of.entity_id) + ":" + std::to_string(number) + ":" + change);
		if(number == 1 && change == "known")
		{
			return std::string{"> Photo 6 of 12, replaced\n\n[See this change](https://x.example/a#change-known)"};
		}
		return std::nullopt;
	};
	const auto base = "/tasks/" + std::to_string(made->id) + "/comment/";

	SECTION("a known change: the task page, the box holding the quote")
	{
		const auto widget = tasks::render_tasks_screen(base + "1/known", fx.context(), prefill);
		REQUIRE(widget != nullptr);
		CHECK(asked == std::vector<std::string>{"page:12:1:known"});
		auto* const box = dynamic_cast<Wt::WTextArea*>(widget->findById("comment-body"));
		REQUIRE(box != nullptr);
		CHECK(box->text().toUTF8() ==
		      "> Photo 6 of 12, replaced\n\n[See this change](https://x.example/a#change-known)");
		CHECK(app.focus() == "comment-body");
		CHECK(render(*widget).find("Review: Draft of the FRC page") != std::string::npos);
	}
	SECTION("an unknown change or submission is the 404")
	{
		CHECK(tasks::render_tasks_screen(base + "1/unknown", fx.context(), prefill) == nullptr);
		CHECK(tasks::render_tasks_screen(base + "2/known", fx.context(), prefill) == nullptr);
	}
	SECTION("a task that is not a review is the 404, never asked")
	{
		CHECK(tasks::render_tasks_screen("/tasks/" + std::to_string(plain) + "/comment/1/known", fx.context(),
		                                 prefill) == nullptr);
		CHECK(asked.empty());
	}
	SECTION("a task that does not exist, or no way to quote, is the 404")
	{
		CHECK(tasks::render_tasks_screen("/tasks/987654/comment/1/known", fx.context(), prefill) == nullptr);
		CHECK(tasks::render_tasks_screen(base + "1/known", fx.context()) == nullptr);
	}
	SECTION("a closed (archived) review is the 404, never asked")
	{
		REQUIRE(fx.tasks_store.close_review(review, "Published", 2).has_value());
		CHECK(tasks::render_tasks_screen(base + "1/known", fx.context(), prefill) == nullptr);
		CHECK(asked.empty());
	}
	SECTION("once the quote is posted, the address is the task's own, so a reload does not quote again")
	{
		app.setInternalPath(base + "1/known");
		const auto widget = tasks::render_tasks_screen(base + "1/known", fx.context(), prefill);
		REQUIRE(widget != nullptr);
		auto* const post = dynamic_cast<Wt::WPushButton*>(widget->findById("comment-post"));
		REQUIRE(post != nullptr);
		post->clicked().emit(Wt::WMouseEvent{});
		REQUIRE(fx.tasks_store.comments_for(made->id).size() == 1);
		CHECK(app.internalPath() == "/tasks/" + std::to_string(made->id));
	}
}

TEST_CASE("a review task's archive page is the 404: it is archived only with its draft")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	editor_fixture fx{"tasks-shell-archive-review-page"};
	fx.sign_in_as(auth::role::coach, "coach", "Coach Rivera");
	const auto made =
	  fx.tasks_store.submit_review(tasks::review_of{"page", 12}, "Review: Draft of the FRC page", "", 2, {2});
	REQUIRE(made.has_value());
	CHECK(tasks::render_tasks_screen("/tasks/" + std::to_string(made->id) + "/archive", fx.context()) == nullptr);
}
