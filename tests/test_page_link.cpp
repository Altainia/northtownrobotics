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
