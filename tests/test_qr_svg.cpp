#include <catch2/catch_test_macros.hpp>

#include "qr/encoder.hpp"
#include "qr/matrix.hpp"
#include "qr/svg.hpp"

TEST_CASE("the SVG carries an accessible name")
{
	const auto svg = qr::svg_for("https://example.org/claim/abc", "QR code for this claim link");
	REQUIRE(svg.has_value());
	CHECK(svg->find("role=\"img\"") != std::string::npos);
	CHECK(svg->find("aria-label=\"QR code for this claim link\"") != std::string::npos);
}

TEST_CASE("a refused input does not produce an SVG")
{
	// The refusal propagates. Rendering an empty or partial SVG here would
	// put an unscannable code on screen with nothing saying so.
	const auto svg = qr::svg_for(std::string(214, 'x'), "irrelevant");
	REQUIRE_FALSE(svg.has_value());
	CHECK(svg.error() == qr::encode_error::too_long);
}

TEST_CASE("the viewBox includes the quiet zone")
{
	// Four modules of margin on every side. Without it many scanners simply
	// will not lock on, and the failure looks like a bad camera rather than
	// a bad SVG.
	const auto svg = qr::svg_for("hi", "x");
	REQUIRE(svg.has_value());
	// Version 1 is 21 modules, plus 4 each side = 29.
	CHECK(svg->find("viewBox=\"0 0 29 29\"") != std::string::npos);
}

TEST_CASE("a double quote in the aria label is escaped, not left to break out of the attribute")
{
	// The label is passed by the caller. Today's caller passes a constant,
	// but an attribute built by string concatenation is exactly where the
	// next one introduces an injection. The property that matters is that
	// a raw '"' byte never reaches the output unescaped, closing the
	// attribute early and letting whatever follows be parsed as a new
	// one. This pins both halves at once: the quote was escaped (so the
	// attribute cannot be broken out of), and nothing else was needlessly
	// mangled.
	const auto svg = qr::svg_for("hi", "a \" onload=\"alert(1)");
	REQUIRE(svg.has_value());
	CHECK(svg->find("aria-label=\"a &quot; onload=&quot;alert(1)\"") != std::string::npos);
}

TEST_CASE("the rendered module count matches the matrix")
{
	// Count <rect> elements against the matrix's dark modules, so a
	// renderer that drops the last row is caught here rather than by a
	// scanner.
	const auto encoded = qr::encode("hi");
	REQUIRE(encoded.has_value());
	const auto m    = qr::finalize(*encoded);
	int        dark = 0;
	for(int r = 0; r < m.size(); ++r)
	{
		for(int c = 0; c < m.size(); ++c)
		{
			dark += m.dark(r, c) ? 1 : 0;
		}
	}
	const auto svg = qr::svg_for("hi", "x");
	REQUIRE(svg.has_value());
	std::size_t rects = 0;
	for(std::size_t at = svg->find("<rect"); at != std::string::npos; at = svg->find("<rect", at + 1))
	{
		++rects;
	}
	// One background rect plus one per dark module.
	CHECK(rects == static_cast<std::size_t>(dark) + 1);
}
