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

TEST_CASE("raw HTML stays suppressed — task descriptions are member-authored")
{
	// markdown_to_html has only ever rendered editorial copy written by
	// holders of administer_site. Task descriptions point member input at it,
	// which makes this property load-bearing rather than incidental. If a
	// future change passes CMARK_OPT_UNSAFE for editorial convenience, this
	// must fail rather than silently open an XSS path in a student's field.
	const auto html = content::markdown_to_html("<script>alert(1)</script>");
	CHECK(html.find("<script>") == std::string::npos);

	const auto img = content::markdown_to_html("<img src=x onerror=alert(1)>");
	CHECK(img.find("onerror") == std::string::npos);
}

TEST_CASE("dangerous link schemes stay suppressed")
{
	const auto js = content::markdown_to_html("[click](javascript:alert(1))");
	CHECK(js.find("javascript:") == std::string::npos);

	// An ordinary external link must still work — a test asserting only the
	// refusals would pass against a renderer that dropped every link.
	const auto ok = content::markdown_to_html("[GrabCAD](https://grabcad.com/model)");
	CHECK(ok.find("https://grabcad.com/model") != std::string::npos);
}

TEST_CASE("count_images counts the images a body draws, and nothing else")
{
	CHECK(content::count_images("") == 0);
	CHECK(content::count_images("Plain text with a [link](/frc).") == 0);
	CHECK(content::count_images("![A robot](/asset/img/robot.png)") == 1);
	CHECK(content::count_images("Text\n\n- ![one](/a.png)\n- ![two](/b.png)\n") == 2);
	// Inside a link, still drawn.
	CHECK(content::count_images("[![logo](/l.png)](https://example.org)") == 1);
	// Raw HTML is suppressed when rendered, so an <img> tag draws nothing.
	CHECK(content::count_images("<img src=/x.png>") == 0);
}

TEST_CASE("is_link_list is true only for a list of lone links")
{
	// The FRC page's "Our Robots", as seeded.
	CHECK(content::is_link_list("- [Unnamed Robot (2025)](/robots/unnamed-robot-2025)\n"
	                            "- [Louis The XVI.V (2024)](/robots/louis-the-xvi-v-2024)\n"));
	CHECK(content::is_link_list("* [One](/a)\n* [Two](https://example.org/)\n"));

	CHECK_FALSE(content::is_link_list(""));
	CHECK_FALSE(content::is_link_list("[One](/a)"));
	// The Resources page's cards: a bold title and a link in each item.
	CHECK_FALSE(content::is_link_list(
	  "- **FIRST Robotics**\n\n  [https://www.firstinspires.org/](https://www.firstinspires.org/)\n"));
	CHECK_FALSE(content::is_link_list("- [One](/a) and more\n- [Two](/b)\n"));
	CHECK_FALSE(content::is_link_list("- [One](/a)\n- Two\n"));
	CHECK_FALSE(content::is_link_list("- [One](/a)\n\nAfter the list.\n"));
	CHECK_FALSE(content::is_link_list("Before.\n\n- [One](/a)\n"));
	CHECK_FALSE(content::is_link_list("1. [One](/a)\n2. [Two](/b)\n"));
	CHECK_FALSE(content::is_link_list("- [One](/a)\n  - [Nested](/b)\n"));
	CHECK_FALSE(content::is_link_list("- [![logo](/l.png)](/a)\n"));
}

TEST_CASE("keep_link_items drops only the refused lines of a link list")
{
	const auto refuse_b = [](std::string_view url) { return url != "/robots/b"; };

	CHECK(content::keep_link_items("- [A](/robots/a)\n- [B](/robots/b)\n- [C](/robots/c)\n", refuse_b) ==
	      "- [A](/robots/a)\n- [C](/robots/c)\n");
	// The last line, with no newline after it.
	CHECK(content::keep_link_items("- [A](/robots/a)\n- [B](/robots/b)", refuse_b) == "- [A](/robots/a)\n");
	// Nothing refused: the text as it was.
	CHECK(content::keep_link_items("- [A](/robots/a)\n", refuse_b) == "- [A](/robots/a)\n");
	// Not a link list: never thinned, even when it holds a refused link.
	const std::string prose = "See [B](/robots/b) for more.\n";
	CHECK(content::keep_link_items(prose, refuse_b) == prose);
	const std::string cards = "- **B**\n\n  [B](/robots/b)\n";
	CHECK(content::keep_link_items(cards, refuse_b) == cards);
}

TEST_CASE("keep_link_items counts lines as cmark does: a lone CR and a CRLF each end one")
{
	const auto refuse_b = [](std::string_view url) { return url != "/robots/b"; };

	CHECK(content::keep_link_items("- [A](/robots/a)\r- [B](/robots/b)\r- [C](/robots/c)\r", refuse_b) ==
	      "- [A](/robots/a)\r- [C](/robots/c)\r");
	CHECK(content::keep_link_items("- [A](/robots/a)\r\n- [B](/robots/b)\r\n- [C](/robots/c)\r\n", refuse_b) ==
	      "- [A](/robots/a)\r\n- [C](/robots/c)\r\n");
}
