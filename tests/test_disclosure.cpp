#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <stdexcept>
#include <string>

#include "admin_test_fixture.hpp"
#include "widgets/disclosure.hpp"

// ui::add_disclosure (widgets/disclosure.hpp): its <details>/<summary> markup,
// and the class it writes into that markup, which is never anything but a
// plain class name.
TEST_CASE("a disclosure is a details and summary, open when asked, its summary plain text", "[disclosure]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const closed = ui::add_disclosure(&root, "closed-one", "record-days", "Show <b>each</b> day (2)", false);
	REQUIRE(closed != nullptr);
	ui::add_disclosure(&root, "open-one", "by-day-days", "Show the table", true);
	const auto html = render(root);
	CHECK(html.find(R"(<details class="record-days">)") != std::string::npos);
	CHECK(html.find(R"(<summary class="record-days-summary">)") != std::string::npos);
	CHECK(html.find(R"(<details class="by-day-days" open="open">)") != std::string::npos);
	CHECK(html.find("Show &lt;b&gt;each&lt;/b&gt; day (2)") != std::string::npos);
}

TEST_CASE("a disclosure's class is refused unless it is lower-case letters, digits and hyphens", "[disclosure]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	for(const char* bad: {R"(x" onclick="alert(1))", "x${summary}", "", "Record", "a b", "a<b", "a'b"})
	{
		INFO(bad);
		CHECK_THROWS_AS(ui::add_disclosure(&root, "d", bad, "Summary", false), std::invalid_argument);
	}
	CHECK_NOTHROW(ui::add_disclosure(&root, "d2", "record-log-2", "Summary", false));
}

TEST_CASE("a disclosure's hidden suffix is plain text read after its summary", "[disclosure]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	ui::add_disclosure(&root, "with-suffix", "section-block", "Intro", false, ", <i>Text</i>, section 1 of 2");
	const auto html    = render(root);
	const auto summary = html.substr(html.find("<summary"), html.find("</summary>") - html.find("<summary"));
	CHECK(summary.find("Intro") < summary.find("visually-hidden"));
	CHECK(summary.find(R"(class="visually-hidden")") != std::string::npos);
	CHECK(summary.find(", &lt;i&gt;Text&lt;/i&gt;, section 1 of 2") != std::string::npos);

	// None asked, none drawn.
	Wt::WContainerWidget plain;
	ui::add_disclosure(&plain, "no-suffix", "section-block", "Intro", false);
	CHECK(render(plain).find("visually-hidden") == std::string::npos);
}

TEST_CASE("a disclosure drawn open later keeps its summary and content", "[disclosure]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const body = ui::add_disclosure(&root, "later", "section-block", "Intro", false, ", hidden");
	body->addNew<Wt::WText>("Inside");
	CHECK(render(root).find(R"(<details class="section-block">)") != std::string::npos);
	// The holder's own class is the caller's to change: the disclosure's
	// class is kept apart from it.
	body->parent()->setStyleClass("section-list-item");
	ui::set_disclosure_open(body, true);
	const auto html = render(root);
	CHECK(html.find(R"(<details class="section-block" open="open">)") != std::string::npos);
	CHECK(html.find("Intro") != std::string::npos);
	CHECK(html.find(", hidden") != std::string::npos);
	CHECK(html.find("Inside") != std::string::npos);
	ui::set_disclosure_open(body, false);
	CHECK(render(root).find(R"(<details class="section-block">)") != std::string::npos);
}

TEST_CASE("a disclosure's summary words can be a heading with an id of its own", "[disclosure]")
{
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};
	Wt::WContainerWidget       root;
	auto* const body = ui::add_disclosure(&root, "headed", "documents-heading-fold", "Forms", true, ", 2 documents");
	auto* const words = ui::disclosure_summary(body);
	REQUIRE(words != nullptr);
	words->setHtmlTagName("h2");
	words->setInline(false);
	words->setId("headed-name");
	const auto html    = render(root);
	const auto summary = html.substr(html.find("<summary"), html.find("</summary>") - html.find("<summary"));
	CHECK(summary.find(R"(<h2 id="headed-name")") != std::string::npos);
	CHECK(summary.find("Forms</h2>") != std::string::npos);
	CHECK(summary.find("Forms") < summary.find(", 2 documents"));

	// Not a disclosure's content: none.
	Wt::WContainerWidget other;
	CHECK(ui::disclosure_summary(&other) == nullptr);
}
