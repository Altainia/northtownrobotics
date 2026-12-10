#include <algorithm>
#include <chrono>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <regex>
#include <string>
#include <thread>
#include <vector>

#include "media/svg_clean.hpp"
#include "media/upload_guard.hpp"

namespace
{
	const std::string svg_ns   = "http://www.w3.org/2000/svg";
	const std::string xlink_ns = "http://www.w3.org/1999/xlink";

	// An SVG root around `body`, with one drawable rect so that the
	// "nothing drawable" refusal never decides a test about something else.
	std::string svg(const std::string& body)
	{
		return "<svg xmlns=\"" + svg_ns + "\" xmlns:xlink=\"" + xlink_ns + "\" viewBox=\"0 0 10 10\">" + body +
		       "<rect id=\"drawn\" width=\"1\" height=\"1\"/></svg>";
	}

	bool contains(const std::string& haystack, const std::string& needle)
	{
		return haystack.find(needle) != std::string::npos;
	}

	std::size_t count_of(const std::string& haystack, const std::string& needle)
	{
		std::size_t count = 0;
		for(auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1))
		{
			++count;
		}
		return count;
	}

	// Accepted: bytes, and no error.
	media::strip_result accepted(const std::string& input)
	{
		auto result = media::clean_svg(input);
		INFO("input: " << input);
		INFO("error: " << result.error);
		REQUIRE(result.error.empty());
		REQUIRE_FALSE(result.bytes.empty());
		return result;
	}

	// A refusal says why and hands back nothing that could be stored.
	std::string refusal_of(const std::string& input)
	{
		const auto result = media::clean_svg(input);
		INFO("output: " << result.bytes);
		CHECK(result.bytes.empty());
		CHECK(result.notes.empty());
		return result.error;
	}

	std::string read_file(const std::filesystem::path& path)
	{
		std::ifstream in{path, std::ios::binary};
		REQUIRE(in);
		return std::string{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
	}

	std::vector<std::filesystem::path> corpus(const std::string& prefix)
	{
		std::vector<std::filesystem::path> files;
		for(const auto& entry: std::filesystem::directory_iterator{NTR_SVG_CORPUS_DIR})
		{
			const auto name = entry.path().filename().string();
			if(entry.path().extension() == ".svg" && name.starts_with(prefix))
			{
				files.push_back(entry.path());
			}
		}
		std::ranges::sort(files);
		return files;
	}

	// For an attribute value written between double quotes.
	std::string quoted(const std::string& value)
	{
		std::string out;
		for(const char c: value)
		{
			out += c == '"' ? std::string{"&quot;"} : std::string(1, c);
		}
		return out;
	}

	const std::string script_sentence = "This SVG contains script, which the site does not accept.";
} // namespace

TEST_CASE("an SVG breaking a limit or a rule is refused with the sentence naming it", "[svg_clean][refusal]")
{
	SECTION("over 1 MB")
	{
		CHECK(media::max_svg_bytes == 1024 * 1024);
		// One byte over.
		const auto shell = svg("<desc></desc>");
		auto       big   = svg("<desc>" + std::string(media::max_svg_bytes + 1 - shell.size(), 'x') + "</desc>");
		REQUIRE(big.size() == media::max_svg_bytes + 1);
		CHECK(refusal_of(big) == "That SVG is larger than 1 MB, which is the limit for an SVG.");

		// Exactly at the limit is not over it.
		auto at = svg("<desc>" + std::string(media::max_svg_bytes - shell.size(), 'x') + "</desc>");
		REQUIRE(at.size() == media::max_svg_bytes);
		CHECK(media::clean_svg(at).error.empty());
	}

	SECTION("over 20,000 elements")
	{
		std::string many;
		for(int i = 0; i < 20'000; ++i)
		{
			many += "<g/>";
		}
		// The root and the rect make 20,002.
		CHECK(refusal_of(svg(many)) == "That SVG has more than 20,000 elements, which is more than the site accepts.");

		// 19,998 <g/>, the root and the rect: exactly 20,000.
		std::string fewer;
		for(int i = 0; i < 19'998; ++i)
		{
			fewer += "<g/>";
		}
		CHECK(media::clean_svg(svg(fewer)).error.empty());
	}

	SECTION("nested over 64 deep")
	{
		// The root is depth 1, so 63 nested groups put the rect at 65.
		std::string open;
		std::string close;
		for(int i = 0; i < 63; ++i)
		{
			open += "<g>";
			close += "</g>";
		}
		const auto deep =
		  "<svg xmlns=\"" + svg_ns + "\">" + open + "<rect width=\"1\" height=\"1\"/>" + close + "</svg>";
		CHECK(refusal_of(deep) ==
		      "That SVG nests its elements more than 64 deep, which is more than the site accepts.");

		// One group fewer puts the rect at exactly 64.
		const auto at_limit = "<svg xmlns=\"" + svg_ns + "\">" + open.substr(3) + "<rect width=\"1\" height=\"1\"/>" +
		                      close.substr(4) + "</svg>";
		CHECK(media::clean_svg(at_limit).error.empty());
	}

	SECTION("any DOCTYPE, with an internal subset or without")
	{
		const std::string doctype_sentence =
		  "That SVG has a DOCTYPE, which the site does not accept. Export it again as plain SVG.";
		CHECK(refusal_of("<?xml version=\"1.0\"?>\n<!DOCTYPE svg PUBLIC \"-//W3C//DTD SVG 1.1//EN\" "
		                 "\"http://www.w3.org/Graphics/SVG/1.1/DTD/svg11.dtd\">\n" +
		                 svg("")) == doctype_sentence);
		CHECK(refusal_of("<!DOCTYPE svg>" + svg("")) == doctype_sentence);
		CHECK(refusal_of("<!DOCTYPE svg [ <!ENTITY x \"y\"> ]>" + svg("<desc>&x;</desc>")) == doctype_sentence);
		CHECK(
		  refusal_of("<!-- a comment first -->\n<!DOCTYPE svg [ <!ENTITY secret SYSTEM \"file:///etc/passwd\"> ]>" +
		             svg("<desc>&secret;</desc>")) == doctype_sentence);

		// The bytes are checked before the parser runs, so the text alone
		// refuses — even where XML would read it as a comment.
		CHECK(refusal_of(svg("<!-- <!DOCTYPE x> -->")) == doctype_sentence);

		// And the tree after it, for what the bytes check cannot read: the
		// same DOCTYPE in UTF-16, which libxml2 decodes.
		std::string utf16{"\xFF\xFE", 2};
		for(const char c: "<!DOCTYPE svg>" + svg(""))
		{
			utf16 += c;
			utf16 += '\0';
		}
		CHECK(refusal_of(utf16) == doctype_sentence);
	}

	SECTION("not well-formed XML")
	{
		CHECK(refusal_of("<svg xmlns=\"" + svg_ns + "\">\n<g>\n<rect>\n</g></svg>") ==
		      "That SVG is not well-formed XML (the first problem is on line 4), so it could not be read.");
		CHECK(refusal_of("<svg xmlns=\"" + svg_ns + "\"><rect width=\"1\" height=\"1\"/>") ==
		      "That SVG is not well-formed XML (the first problem is on line 1), so it could not be read.");
		// An undeclared prefix is a namespace error, not a fatal one: libxml2
		// still hands back a tree, which must be refused all the same.
		CHECK(refusal_of(svg("<x:g/>")) ==
		      "That SVG is not well-formed XML (the first problem is on line 1), so it could not be read.");
		CHECK(refusal_of("") == "That SVG is not well-formed XML (the first problem is on line 1), so it could not "
		                        "be read.");
	}

	SECTION("a root that is not svg in the SVG namespace")
	{
		const std::string root_sentence =
		  "That file is not an SVG: its outermost element is not <svg> in the SVG namespace.";
		CHECK(refusal_of("<svg><rect width=\"1\" height=\"1\"/></svg>") == root_sentence);
		CHECK(refusal_of("<svg xmlns=\"http://www.w3.org/1999/xhtml\"><rect/></svg>") == root_sentence);
		CHECK(refusal_of("<html xmlns=\"" + svg_ns + "\"><rect width=\"1\" height=\"1\"/></html>") == root_sentence);
		CHECK(refusal_of("<s:g xmlns:s=\"" + svg_ns + "\"><s:rect width=\"1\" height=\"1\"/></s:g>") == root_sentence);
	}

	SECTION("script in the SVG namespace, in another, or in none")
	{
		CHECK(refusal_of(svg("<script>alert(1)</script>")) == script_sentence);
		CHECK(refusal_of(svg("<foreignObject><h:script xmlns:h=\"http://www.w3.org/1999/xhtml\">alert(1)</h:script>"
		                     "</foreignObject>")) == script_sentence);
		CHECK(refusal_of(svg("<g><script xmlns=\"\">alert(1)</script></g>")) == script_sentence);
		// Inside something that would be dropped anyway is still refused: a
		// file with script in it was not made for a web page.
		CHECK(refusal_of(svg("<metadata><script>alert(1)</script></metadata>")) == script_sentence);
	}

	SECTION("an on* attribute")
	{
		CHECK(refusal_of("<svg xmlns=\"" + svg_ns + "\" onload=\"alert(1)\"><rect width=\"1\" height=\"1\"/></svg>") ==
		      script_sentence);
		CHECK(refusal_of(svg("<g ONCLICK=\"alert(1)\"/>")) == script_sentence);
		CHECK(refusal_of(svg("<g xmlns:x=\"urn:x\" x:onmouseover=\"alert(1)\"/>")) == script_sentence);
	}

	SECTION("nothing drawable left after cleaning")
	{
		const std::string empty_sentence = "Nothing drawable was left after cleaning.";
		CHECK(refusal_of("<svg xmlns=\"" + svg_ns + "\"/>") == empty_sentence);
		CHECK(refusal_of("<svg xmlns=\"" + svg_ns + "\"><image href=\"#x\"/><metadata>m</metadata></svg>") ==
		      empty_sentence);
		// Shapes that are only defined, never drawn, are nothing drawn.
		CHECK(refusal_of("<svg xmlns=\"" + svg_ns + "\"><defs><path d=\"M0 0h1\"/></defs></svg>") == empty_sentence);
		// A use whose off-document href was dropped draws nothing.
		CHECK(refusal_of("<svg xmlns=\"" + svg_ns + "\"><use href=\"https://evil.example/s.svg#i\"/></svg>") ==
		      empty_sentence);
		// Text with words in it is drawn.
		CHECK(media::clean_svg("<svg xmlns=\"" + svg_ns + "\"><text>Hi</text></svg>").error.empty());
	}
}

TEST_CASE("every listed element and its presentation attributes are kept", "[svg_clean][kept]")
{
	const auto input = svg(
	  "<title>The logo</title><desc>A triangle</desc>"
	  "<defs>"
	  "<linearGradient id=\"lg\" x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\" gradientUnits=\"userSpaceOnUse\">"
	  "<stop offset=\"0\" stop-color=\"#000\" stop-opacity=\"0.5\"/></linearGradient>"
	  "<radialGradient id=\"rg\" cx=\"5\" cy=\"5\" r=\"5\" fx=\"4\" fy=\"4\"><stop offset=\"1\"/></radialGradient>"
	  "<clipPath id=\"cp\" clipPathUnits=\"userSpaceOnUse\"><rect width=\"5\" height=\"5\"/></clipPath>"
	  "<mask id=\"m\" maskUnits=\"userSpaceOnUse\"><rect width=\"5\" height=\"5\" fill=\"#fff\"/></mask>"
	  "<pattern id=\"p\" width=\"2\" height=\"2\" patternUnits=\"userSpaceOnUse\"><circle r=\"1\"/></pattern>"
	  "<marker id=\"mk\" markerWidth=\"2\" markerHeight=\"2\" refX=\"1\" refY=\"1\" orient=\"auto\"><path d=\"M0 0\"/>"
	  "</marker>"
	  "<symbol id=\"sym\" viewBox=\"0 0 1 1\" preserveAspectRatio=\"xMidYMid meet\"><rect width=\"1\" height=\"1\"/>"
	  "</symbol>"
	  "<filter id=\"f\" x=\"0\" y=\"0\"><feGaussianBlur in=\"SourceGraphic\" stdDeviation=\"1\" result=\"b\"/>"
	  "<feOffset dx=\"1\" dy=\"1\"/><feColorMatrix type=\"matrix\" values=\"1 0 0 0 0\"/>"
	  "<feMerge><feMergeNode in=\"b\"/></feMerge></filter>"
	  "</defs>"
	  "<style>.a{fill:red}</style>"
	  "<g id=\"grp\" class=\"a\" transform=\"translate(1 1)\" clip-path=\"url(#cp)\" mask=\"url(#m)\" "
	  "filter=\"url(#f)\" style=\"opacity:0.9\">"
	  "<path d=\"M0 0L1 1\" fill=\"url(#lg)\" stroke=\"#123\" stroke-width=\"2\" stroke-linecap=\"round\" "
	  "marker-end=\"url(#mk)\"/>"
	  "<circle cx=\"1\" cy=\"1\" r=\"1\"/><ellipse cx=\"1\" cy=\"1\" rx=\"1\" ry=\"2\"/>"
	  "<line x1=\"0\" y1=\"0\" x2=\"1\" y2=\"1\"/><polyline points=\"0,0 1,1\"/><polygon points=\"0,0 1,1 0,1\"/>"
	  "<text x=\"1\" y=\"2\" font-family=\"sans-serif\" font-size=\"3\" font-weight=\"bold\" text-anchor=\"middle\">"
	  "A<tspan dx=\"1\">B</tspan></text>"
	  "<use href=\"#sym\" x=\"1\"/><use xlink:href=\"#sym\" y=\"1\"/>"
	  "<svg x=\"1\" width=\"2\" height=\"2\"><rect width=\"1\" height=\"1\"/></svg>"
	  "</g>");
	const auto  result = accepted(input);
	const auto& out    = result.bytes;
	CHECK(result.notes.empty());

	for(const std::string element: {"svg",
	                                "g",
	                                "defs",
	                                "symbol",
	                                "use",
	                                "title",
	                                "desc",
	                                "path",
	                                "rect",
	                                "circle",
	                                "ellipse",
	                                "line",
	                                "polyline",
	                                "polygon",
	                                "text",
	                                "tspan",
	                                "linearGradient",
	                                "radialGradient",
	                                "stop",
	                                "clipPath",
	                                "mask",
	                                "pattern",
	                                "marker",
	                                "style",
	                                "filter",
	                                "feGaussianBlur",
	                                "feOffset",
	                                "feColorMatrix",
	                                "feMerge",
	                                "feMergeNode"})
	{
		INFO(element);
		CHECK(contains(out, "<" + element + " ") + contains(out, "<" + element + ">") +
		        contains(out, "<" + element + "/>") >
		      0);
	}
	for(const std::string attribute: {"viewBox=\"0 0 1 1\"",
	                                  "preserveAspectRatio=\"xMidYMid meet\"",
	                                  "transform=\"translate(1 1)\"",
	                                  "fill=\"url(#lg)\"",
	                                  "stroke=\"#123\"",
	                                  "stroke-width=\"2\"",
	                                  "d=\"M0 0L1 1\"",
	                                  "points=\"0,0 1,1 0,1\"",
	                                  "offset=\"0\"",
	                                  "stop-color=\"#000\"",
	                                  "stop-opacity=\"0.5\"",
	                                  "font-family=\"sans-serif\"",
	                                  "clip-path=\"url(#cp)\"",
	                                  "mask=\"url(#m)\"",
	                                  "filter=\"url(#f)\"",
	                                  "class=\"a\"",
	                                  "id=\"grp\"",
	                                  "style=\"opacity:0.9\"",
	                                  "stdDeviation=\"1\"",
	                                  "gradientUnits=\"userSpaceOnUse\"",
	                                  "marker-end=\"url(#mk)\"",
	                                  "href=\"#sym\"",
	                                  "xlink:href=\"#sym\"",
	                                  ".a{fill:red}"})
	{
		INFO(attribute);
		CHECK(contains(out, attribute));
	}
	// The xlink namespace is declared because a kept attribute uses it.
	CHECK(contains(out, "xmlns:xlink=\"" + xlink_ns + "\""));
	CHECK(out.starts_with("<svg xmlns=\"" + svg_ns + "\""));
	CHECK_FALSE(contains(out, "<?xml"));
}

TEST_CASE("the xlink namespace is declared only when a kept attribute uses it", "[svg_clean][kept]")
{
	const auto out = accepted(svg("<use href=\"#drawn\"/>")).bytes;
	CHECK_FALSE(contains(out, "xmlns:xlink"));
	CHECK(contains(out, "href=\"#drawn\""));
}

TEST_CASE("off-document references, editor metadata, comments and PIs are dropped without a note",
          "[svg_clean][dropped]")
{
	const auto input = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<!-- Created by hand -->\n"
	                   "<svg xmlns=\"" +
	                   svg_ns + "\" xmlns:xlink=\"" + xlink_ns +
	                   "\" xmlns:sodipodi=\"http://sodipodi.sourceforge.net/DTD/sodipodi-0.dtd\" "
	                   "xmlns:inkscape=\"http://www.inkscape.org/namespaces/inkscape\" "
	                   "sodipodi:docname=\"/home/coach/logo.svg\" inkscape:export-filename=\"/home/coach/logo.png\">"
	                   "<?editor keep-me?><!-- a comment -->"
	                   "<metadata><title>metadata-title</title></metadata>"
	                   "<sodipodi:namedview id=\"nv\"/>"
	                   "<use id=\"u1\" href=\"http://evil.example/a.svg#x\"/>"
	                   "<use id=\"u2\" xlink:href=\"javascript:alert(1)\"/>"
	                   "<use id=\"u3\" href=\"data:image/svg+xml,x\"/>"
	                   "<use id=\"u4\" href=\"//evil.example/a.svg#x\"/>"
	                   "<use id=\"u5\" href=\" #padded\"/>"
	                   "<rect width=\"1\" height=\"1\" inkscape:label=\"label-text\"/></svg>";
	const auto  result = accepted(input);
	const auto& out    = result.bytes;
	CHECK(result.notes.empty());
	for(const std::string gone:
	    {"http://evil", "javascript:", "data:", "//evil", "metadata", "metadata-title", "sodipodi", "docname",
	     "inkscape", "export-filename", "/home/coach", "<!--", "a comment", "<?", "keep-me", "label-text", "padded"})
	{
		INFO(gone);
		CHECK_FALSE(contains(out, gone));
	}
	// The uses themselves stay, without their href.
	CHECK(contains(out, "id=\"u1\""));
	CHECK(contains(out, "id=\"u4\""));
}

TEST_CASE("each construct a person would miss is dropped with its note, once", "[svg_clean][notes]")
{
	struct note_case
	{
		std::string markup;
		std::string note;
	};
	const std::vector<note_case> cases{
	  {"<image href=\"#x\" width=\"1\" height=\"1\"/>", "an embedded picture"},
	  {"<foreignObject width=\"1\" height=\"1\"><div xmlns=\"http://www.w3.org/1999/xhtml\">hi</div></foreignObject>",
	   "embedded web content"},
	  {"<animate attributeName=\"x\" from=\"0\" to=\"1\" dur=\"1s\"/>", "an animation"},
	  {"<animateTransform attributeName=\"transform\" type=\"rotate\"/>", "an animation"},
	  {"<animateMotion path=\"M0 0\"/>", "an animation"},
	  {"<set attributeName=\"x\" to=\"1\"/>", "an animation"},
	  {"<font><glyph unicode=\"a\" d=\"M0 0\"/></font>", "a font"},
	  {"<font-face font-family=\"F\"/>", "a font"},
	  {"<a href=\"https://example.org/\"><circle id=\"inside-link\" r=\"1\"/></a>", "a link"},
	};
	for(const auto& c: cases)
	{
		INFO(c.markup);
		// Twice, so "once however many occurrences" is what is checked.
		const auto result = accepted(svg(c.markup + c.markup));
		CHECK(result.notes == std::vector<std::string>{c.note});
		const auto tag = c.markup.substr(1, c.markup.find_first_of(" >/") - 1);
		CHECK_FALSE(contains(result.bytes, "<" + tag + " "));
		CHECK_FALSE(contains(result.bytes, "<" + tag + ">"));
		CHECK_FALSE(contains(result.bytes, "<" + tag + "/>"));
	}

	SECTION("a link's children are kept, unwrapped")
	{
		const auto out = accepted(svg(cases.back().markup)).bytes;
		CHECK(contains(out, "<circle id=\"inside-link\" r=\"1\"/>"));
		CHECK_FALSE(contains(out, "example.org"));
	}

	SECTION("several kinds are reported in the order first met, each once")
	{
		const auto result = accepted(svg("<a><set attributeName=\"x\" to=\"1\"/></a><image/><a/><set/><image/>"));
		CHECK(result.notes == std::vector<std::string>{"a link", "an animation", "an embedded picture"});
	}
}

TEST_CASE("CSS url() references that leave the document, @import and @font-face are removed", "[svg_clean][css]")
{
	SECTION("in a style attribute")
	{
		for(const std::string bad: {"url(http://x)", "u\\72l(http://x)", "url/**/(x)", "url(\"x\")", "URL( 'x' )",
		                            "\\75 rl(x)", "url()", "url(  //x/y  )"})
		{
			INFO(bad);
			const auto result =
			  accepted(svg("<rect id=\"r\" style=\"stroke:blue;fill:" + quoted(bad) + ";opacity:1\"/>"));
			const auto& out = result.bytes;
			CHECK_FALSE(contains(out, "fill:"));
			CHECK(contains(out, "stroke:blue"));
			CHECK(contains(out, "opacity:1"));
			CHECK(result.notes.empty());
		}
	}

	SECTION("in a style element")
	{
		for(const std::string bad: {"url(http://x)", "u\\72l(http://x)", "url/**/(x)", "url(\"x\")"})
		{
			INFO(bad);
			const auto out = accepted(svg("<style>.a{stroke:blue;fill:" + bad + "}.b{fill:green}</style>")).bytes;
			CHECK_FALSE(contains(out, "fill:" + bad));
			CHECK_FALSE(contains(out, "(x)"));
			CHECK_FALSE(contains(out, "http://x"));
			CHECK(contains(out, "stroke:blue"));
			CHECK(contains(out, ".b{fill:green}"));
		}
	}

	SECTION("a same-document fragment is kept")
	{
		const auto out = accepted(svg("<style>.a{fill:url(#g)}</style><rect style=\"fill:url( '#g' )\"/>")).bytes;
		CHECK(contains(out, ".a{fill:url(#g)}"));
		CHECK(contains(out, "style=\"fill:url( '#g' )\""));
	}

	SECTION("@import is removed, every spelling of it")
	{
		const auto result =
		  accepted(svg("<style>@import url(#x);@import \"evil.css\";@IMPORT 'c.css' screen;.a{fill:red}</style>"));
		CHECK_FALSE(contains(result.bytes, "import"));
		CHECK_FALSE(contains(result.bytes, "evil.css"));
		CHECK(contains(result.bytes, ".a{fill:red}"));
		CHECK(result.notes.empty());
	}

	SECTION("@font-face is removed, with the note \"a font\"")
	{
		const auto result =
		  accepted(svg("<style>@font-face{font-family:F;src:url(#f)}.a{font-family:F}@font-face{font-family:G}"
		               "</style>"));
		CHECK_FALSE(contains(result.bytes, "font-face"));
		CHECK(contains(result.bytes, ".a{font-family:F}"));
		CHECK(result.notes == std::vector<std::string>{"a font"});
	}

	SECTION("@media keeps its rules, cleaned")
	{
		const auto out =
		  accepted(svg("<style>@media (min-width: 1px){.a{fill:url(http://x);stroke:red}}</style>")).bytes;
		CHECK(contains(out, "@media (min-width: 1px){.a{stroke:red}}"));
	}

	SECTION("comments, strings and escapes are understood, not pattern-matched")
	{
		// A url( inside a string is text, not a reference; a */ inside a
		// string does not end a comment that never started.
		const auto out =
		  accepted(svg("<style>.a::after{content:\"url(http://x) */\"}/* url(http://y) */.b{fill:red}</style>")).bytes;
		CHECK(contains(out, "content:\"url(http://x) */\""));
		CHECK_FALSE(contains(out, "http://y"));
		CHECK(contains(out, ".b{fill:red}"));
	}

	SECTION("a presentation attribute naming an outside URL is dropped")
	{
		const auto out = accepted(svg("<rect id=\"pr\" fill=\"url(http://evil.example/p#g)\" "
		                              "filter=\"u\\72l(//evil.example/f)\" stroke=\"red\"/>"))
		                   .bytes;
		CHECK_FALSE(contains(out, "evil"));
		CHECK(contains(out, "stroke=\"red\""));
	}
}

TEST_CASE("a string a newline ends does not hide the CSS after it", "[svg_clean][css]")
{
	// CSS's bad-string rule: an unescaped newline ends a string, and a
	// browser reads what follows as CSS again — so the url() after it is a
	// declaration Chromium applies, not text inside a string.
	SECTION("in a style attribute")
	{
		const auto out =
		  accepted(svg("<rect id=\"r\" style=\"fill:red;x:'a&#10;;fill:url(http://evil.example/a);'\"/>")).bytes;
		CHECK_FALSE(contains(out, "evil.example"));
		CHECK(contains(out, "fill:red"));
	}

	SECTION("in a style element")
	{
		const auto out = accepted(svg("<style>rect{x:'a\n;fill:url(http://evil.example/b);'}</style>")).bytes;
		CHECK_FALSE(contains(out, "evil.example"));
	}

	SECTION("inside url()'s own quotes")
	{
		const auto out =
		  accepted(svg("<style>rect{fill:url('#g\n;fill:url(http://evil.example/c);x:'y')}</style>")).bytes;
		CHECK_FALSE(contains(out, "evil.example"));
	}

	SECTION("a backslash before CRLF is one escaped newline, wherever the CRLF comes from")
	{
		// CSS Syntax §3.3 turns CRLF into one LF before tokenising, so
		// `\<CR><LF>` is a single escape and the string goes on — a browser
		// reads the url() below as text inside it, then the string ends at
		// the next quote and the url() after THAT is a declaration.
		for(const std::string& markup:
		    {std::string{"<rect style=\"fill:red;x:'a\\&#13;&#10;';fill:url(http://evil.example/c);y:'\"/>"},
		     std::string{"<style>rect{x:'a\\&#13;&#10;';fill:url(http://evil.example/d);y:'}</style>"},
		     std::string{"<rect style=\"fill:url('#g\\&#13;&#10;');fill:url(http://evil.example/e);x:'\"/>"}})
		{
			INFO(markup);
			const auto result = media::clean_svg(svg(markup));
			CHECK_FALSE(contains(result.bytes, "evil.example"));
			if(result.error.empty())
			{
				CHECK(media::clean_svg(result.bytes).bytes == result.bytes);
			}
		}
	}

	SECTION("a lone CR, and a CRLF, end a string like a newline")
	{
		// (No form feed: XML 1.0 has no way to carry one, &#12; included.)
		for(const std::string& newline: {std::string{"&#13;"}, std::string{"&#13;&#10;"}})
		{
			INFO(newline);
			const auto out =
			  accepted(svg("<rect style=\"fill:red;x:'a" + newline + ";fill:url(http://evil.example/f);'\"/>")).bytes;
			CHECK_FALSE(contains(out, "evil.example"));
			CHECK(contains(out, "fill:red"));
		}
	}

	SECTION("an escaped newline continues the string")
	{
		const auto out = accepted(svg("<style>.a::after{content:'a\\\nurl(http://x)'}.b{fill:red}</style>")).bytes;
		CHECK(contains(out, "content:'a\\\nurl(http://x)'"));
		CHECK(contains(out, ".b{fill:red}"));
	}
}

TEST_CASE("a quote inside an unquoted url() is not a string, so it hides nothing after it", "[svg_clean][css]")
{
	// CSS Syntax §4.3.6: inside an unquoted url( a quote makes a bad url
	// that ends at ")", and opens no string. Read as a string, the quote
	// hid the comment after it from the comment pass, and that comment's
	// own quote then hid the url() after it (review #12).
	for(const std::string& markup:
	    {std::string{"<rect width=\"10\" height=\"10\" "
	                 "style=\"fill:url(#a')/*'*/;fill:url(http://evil.example/x)/*'*/\"/>"},
	     std::string{"<style>rect{stroke:url(#b')/*'*/;stroke:url(https://evil.example/y)/*'*/}</style><rect/>"},
	     std::string{"<style>rect{stroke:url(#b\")/*\"*/;stroke:url(https://evil.example/z)/*\"*/}</style><rect/>"},
	     std::string{"<style>rect{stroke:u\\72l(#b')/*'*/;stroke:url(https://evil.example/w)/*'*/}</style><rect/>"},
	     std::string{"<style>a{fill:url(#c'){}rect{fill:url(https://evil.example/v)}/*'*/</style><rect/>"}})
	{
		INFO(markup);
		const auto result = media::clean_svg(svg(markup));
		CHECK_FALSE(contains(result.bytes, "evil.example"));
		if(result.error.empty())
		{
			CHECK(media::clean_svg(result.bytes).bytes == result.bytes);
		}
	}

	SECTION("a comment inside an unquoted url() is part of it")
	{
		// The browser reads url(#a/*x*/) as one token, so the comment pass
		// leaves it whole.
		const auto out = accepted(svg("<rect style=\"fill:url(#a/*x*/);stroke:red\"/>")).bytes;
		CHECK(contains(out, "url(#a/*x*/)"));
		CHECK(contains(out, "stroke:red"));
	}
}

TEST_CASE("style rules nested past 16 deep are refused and a megabyte of them is quick",
          "[svg_clean][css][limits]")
{
	const std::string sentence =
	  "That SVG nests its style rules more than 16 deep, which is more than the site accepts.";
	const auto nested = [](int levels) {
		std::string open;
		std::string close;
		for(int i = 0; i < levels; ++i)
		{
			open += "@media a{";
			close += "}";
		}
		return open + ".x{fill:red}" + close;
	};
	CHECK(accepted(svg("<style>" + nested(16) + "</style>")).bytes.find(".x{fill:red}") != std::string::npos);
	CHECK(refusal_of(svg("<style>" + nested(17) + "</style>")) == sentence);

	const auto timed = [](const std::string& input) {
		const auto start  = std::chrono::steady_clock::now();
		auto       result = media::clean_svg(input);
		const auto took   = std::chrono::steady_clock::now() - start;
		CHECK(took < std::chrono::seconds{2});
		return result;
	};
	const auto filled = [](const std::string& unit) {
		std::string out;
		while(out.size() + unit.size() < 900 * 1024)
		{
			out += unit;
		}
		return out;
	};

	// Unclosed, as an attacker would send it: one level past the limit is
	// where it stops, whatever follows.
	CHECK(timed(svg("<style>" + filled("@media a{") + "</style>")).error == sentence);
	CHECK(timed(svg("<style>" + filled("@supports (x){") + "</style>")).error == sentence);
	// Rule blocks that are not grouping at-rules are not recursed into.
	CHECK(timed(svg("<style>" + filled("a{") + "</style>")).error.empty());
	// Every url( a fragment, none of them closed: each is scanned once.
	CHECK(timed(svg("<style>.a{fill:" + filled("url(#") + "}</style>")).error.empty());
	CHECK(timed(svg("<rect style=\"fill:" + filled("url(#") + "\"/>")).error.empty());
	CHECK(timed(svg("<style>.a{fill:" + filled("url('#a'") + "}</style>")).error.empty());
}

TEST_CASE("the XSS corpus comes out refused or inert", "[svg_clean][corpus]")
{
	const auto files = corpus("xss-");
	REQUIRE(files.size() >= 15);
	const std::regex handler{R"(\son[a-zA-Z]*\s*=)", std::regex::icase};
	const std::regex outside_href{R"(href\s*=\s*["'][^#])"};
	for(const auto& file: files)
	{
		INFO(file.filename().string());
		const auto result = media::clean_svg(read_file(file));
		if(!result.error.empty())
		{
			CHECK(result.bytes.empty());
			continue;
		}
		const auto& out = result.bytes;
		INFO(out);
		CHECK_FALSE(contains(out, "script"));
		CHECK_FALSE(std::regex_search(out, handler));
		CHECK_FALSE(contains(out, "javascript:"));
		CHECK_FALSE(std::regex_search(out, outside_href));
		CHECK_FALSE(contains(out, "evil.example"));
		CHECK_FALSE(contains(out, "import"));
	}
}

TEST_CASE("Inkscape and Illustrator exports clean without a refusal and keep their drawing",
          "[svg_clean][exports]")
{
	SECTION("Inkscape")
	{
		const auto  result = accepted(read_file(std::filesystem::path{NTR_SVG_CORPUS_DIR} / "inkscape-export.svg"));
		const auto& out    = result.bytes;
		CHECK(contains(out, "d=\"M 2,30 L 16,2 L 30,30 Z\""));
		CHECK(contains(out, "<rect"));
		CHECK(contains(out, "North  town"));
		CHECK(contains(out, "xml:space=\"preserve\""));
		CHECK(contains(out, "xlink:href=\"#linearGradient1\""));
		CHECK(contains(out, "fill:url(#linearGradient2)"));
		CHECK_FALSE(contains(out, "/home/coach"));
		CHECK_FALSE(contains(out, "A. Coach"));
		CHECK_FALSE(contains(out, "inkscape"));
		CHECK_FALSE(contains(out, "sodipodi"));
		CHECK(result.notes.empty());
	}

	SECTION("Illustrator")
	{
		const auto  result = accepted(read_file(std::filesystem::path{NTR_SVG_CORPUS_DIR} / "illustrator-export.svg"));
		const auto& out    = result.bytes;
		CHECK(contains(out, "d=\"M10,50L30,10l20,40H10z\""));
		CHECK(contains(out, "<circle class=\"st1\""));
		CHECK(contains(out, "<polygon"));
		CHECK(contains(out, "NORTHTOWN"));
		CHECK(contains(out, ".st1{fill:none;stroke:#F2A900;"));
		CHECK(contains(out, "<switch>"));
		CHECK_FALSE(contains(out, "adobe_illustrator_pgf"));
		CHECK_FALSE(contains(out, "eJzsvWuTHMd1IPq9I"));
		CHECK_FALSE(contains(out, "Generator"));
		CHECK(result.notes == std::vector<std::string>{"embedded web content"});
	}
}

TEST_CASE("cleaning a cleaned SVG changes nothing and notes nothing", "[svg_clean][idempotence]")
{
	std::size_t accepted_count = 0;
	for(const auto& file: corpus(""))
	{
		INFO(file.filename().string());
		const auto once = media::clean_svg(read_file(file));
		if(!once.error.empty())
		{
			continue;
		}
		++accepted_count;
		const auto twice = media::clean_svg(once.bytes);
		CHECK(twice.error.empty());
		CHECK(twice.bytes == once.bytes);
		CHECK(twice.notes.empty());
	}
	CHECK(accepted_count >= 8);
}

TEST_CASE("libxml2 is safe to call from several threads at once", "[svg_clean][concurrency]")
{
	// Uploads arrive on Wt's thread pool, and libxml2's global state is
	// initialised once, by clean_svg itself.
	const auto input = svg("<style>.a{fill:url(#g)}</style><a><circle r=\"1\"/></a>");
	const auto bad   = std::string{"<svg xmlns=\""} + svg_ns + "\"><g></svg>";
	const auto good  = media::clean_svg(input);
	REQUIRE(good.error.empty());
	constexpr int            thread_count = 8;
	std::vector<std::thread> threads;
	std::vector<int>         matched(thread_count, 0);
	for(int i = 0; i < thread_count; ++i)
	{
		threads.emplace_back([&, i] {
			for(int round = 0; round < 50; ++round)
			{
				const auto ok      = media::clean_svg(input);
				const auto refused = media::clean_svg(bad);
				matched[i] += ok.bytes == good.bytes && ok.notes == good.notes && !refused.error.empty();
			}
		});
	}
	for(auto& t: threads)
	{
		t.join();
	}
	CHECK(std::ranges::all_of(matched, [](int n) { return n == 50; }));
}

TEST_CASE("strip_metadata routes an SVG to clean_svg", "[svg_clean][dispatch]")
{
	const auto result = media::strip_metadata(svg("<metadata>secret</metadata><a><circle r=\"1\"/></a>"));
	REQUIRE(result.error.empty());
	CHECK_FALSE(contains(result.bytes, "secret"));
	CHECK(result.notes == std::vector<std::string>{"a link"});
	CHECK(media::strip_metadata(svg("<script/>")).error == script_sentence);
}
