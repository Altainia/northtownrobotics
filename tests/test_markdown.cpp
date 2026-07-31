#include <catch2/catch_test_macros.hpp>
#include <string>

#include "content/markdown.hpp"

TEST_CASE("paragraphs and inline emphasis render")
{
	const auto html = content::markdown_to_html("Hello **world**.");
	REQUIRE(html.find("<p>") != std::string::npos);
	REQUIRE(html.find("<strong>world</strong>") != std::string::npos);
}

TEST_CASE("lists and links render")
{
	const auto html = content::markdown_to_html("- one\n- two\n");
	REQUIRE(html.find("<ul>") != std::string::npos);
	REQUIRE(html.find("<li>one</li>") != std::string::npos);

	const auto link = content::markdown_to_html("[FIRST](https://firstinspires.org)");
	REQUIRE(link.find("href=\"https://firstinspires.org\"") != std::string::npos);
}

TEST_CASE("headings render at the requested level")
{
	const auto html = content::markdown_to_html("## About Us");
	REQUIRE(html.find("<h2>About Us</h2>") != std::string::npos);
}

TEST_CASE("raw HTML in Markdown is not passed through")
{
	// Tier 1 copy is trusted, but suppressing raw HTML keeps the rendered
	// output predictable and means the CMS in sub-project 3 can hand editors
	// Markdown without also handing them script injection.
	const auto html = content::markdown_to_html("<script>alert('x')</script>");
	REQUIRE(html.find("<script>") == std::string::npos);
}

TEST_CASE("empty input produces empty output")
{
	REQUIRE(content::markdown_to_html("").empty());
}
