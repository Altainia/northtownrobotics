#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include <string>

#include "widgets/page_link.hpp"

TEST_CASE("only one of this site's own paths may be navigated to in session", "[page_link]")
{
	CHECK(ui::is_in_session_path("/admin/accounts"));
	CHECK(ui::is_in_session_path("/admin/accounts/role/student/find/Ava Quill"));
	CHECK(ui::is_in_session_path("/attendance/"));
	CHECK(ui::is_in_session_path("/"));

	CHECK_FALSE(ui::is_in_session_path(""));
	CHECK_FALSE(ui::is_in_session_path("admin"));
	CHECK_FALSE(ui::is_in_session_path("//evil.example/admin"));
	CHECK_FALSE(ui::is_in_session_path("https://evil.example/"));
	CHECK_FALSE(ui::is_in_session_path("javascript:alert(1)"));
	CHECK_FALSE(ui::is_in_session_path("/admin?x=1"));
	CHECK_FALSE(ui::is_in_session_path("/admin#top"));
	CHECK_FALSE(ui::is_in_session_path("/\\evil.example"));
	CHECK_FALSE(ui::is_in_session_path("/admin\n/x"));
	CHECK_FALSE(ui::is_in_session_path(std::string{"/admin\0x", 8}));
}

TEST_CASE("in_session marks a page link with its path and focus fallback; in_place marks a handled one",
          "[page_link]")
{
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	auto* const plain = c.addNew<Wt::WAnchor>(ui::page_link("/admin/accounts/role/coach"));
	ui::in_session(plain, "/admin/accounts/role/coach");
	CHECK(plain->link().type() == Wt::LinkType::Url);
	CHECK(plain->attributeValue("data-in-session").toUTF8() == "/admin/accounts/role/coach");
	CHECK(plain->attributeValue("data-in-session-focus").toUTF8().empty());

	auto* const season = c.addNew<Wt::WAnchor>(ui::page_link("/attendance/"));
	ui::in_session(season, "/attendance/", "attendance-range-label");
	CHECK(season->attributeValue("data-in-session-focus").toUTF8() == "attendance-range-label");

	auto* const sort = c.addNew<Wt::WAnchor>(ui::page_link("/attendance/sort/hours"));
	ui::in_place(sort);

	std::stringstream out;
	c.htmlText(out);
	const auto html = out.str();
	INFO(html);
	CHECK(html.find(R"(data-in-session="/admin/accounts/role/coach")") != std::string::npos);
	CHECK(html.find("data-in-place") != std::string::npos);
}

TEST_CASE("in_session leaves a path it cannot send unmarked, so the click follows the href", "[page_link]")
{
	// A search typed with '?' or '\\' reaches a chip's path. The server
	// refuses such a path, so a marked link would swallow the click and do
	// nothing; unmarked, the page link's encoded href still works.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};
	Wt::WContainerWidget       c;

	for(const auto* const path: {"/admin/accounts/role/student/find/O?Brien", "/admin/accounts/find/a\\b",
	                             "/admin/accounts/find/a#b"})
	{
		INFO(path);
		auto* const link = c.addNew<Wt::WAnchor>(ui::page_link(path));
		ui::in_session(link, path, "somewhere");
		CHECK(link->attributeValue("data-in-session").toUTF8().empty());
		CHECK(link->attributeValue("data-in-session-focus").toUTF8().empty());
	}
	std::stringstream out;
	c.htmlText(out);
	CHECK(out.str().find("data-in-session") == std::string::npos);
}
