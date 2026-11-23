#include "qr/svg.hpp"

#include <format>
#include <iterator>

#include "qr/encoder.hpp"
#include "qr/matrix.hpp"

namespace qr
{
	namespace
	{
		// Four modules of margin on every side. Without it many scanners
		// will not lock on, and the failure looks like a bad camera rather
		// than a bad image.
		constexpr int quiet_zone = 4;

		// Escapes text for placement inside a double-quoted HTML attribute.
		// The attribute is always double-quoted, so the property that
		// matters is that a raw '"' byte never reaches the output unescaped
		// — that is what prevents breaking out of the attribute. & < >
		// are escaped alongside it per the ordinary XML/HTML rule.
		std::string escape_attribute(const std::string& text)
		{
			std::string out;
			out.reserve(text.size());
			for(char c : text)
			{
				switch(c)
				{
					case '&':
						out += "&amp;";
						break;
					case '<':
						out += "&lt;";
						break;
					case '>':
						out += "&gt;";
						break;
					case '"':
						out += "&quot;";
						break;
					default:
						out += c;
				}
			}
			return out;
		}
	} // namespace

	std::expected<std::string, encode_error> svg_for(const std::string& text, const std::string& aria_label)
	{
		const auto encoded = encode(text);
		if(!encoded)
		{
			// Propagate the refusal rather than rendering anything. An
			// unscannable code on screen with nothing saying so is worse
			// than no code at all.
			return std::unexpected(encoded.error());
		}

		const matrix m    = finalize(*encoded);
		const int    side = m.size() + 2 * quiet_zone;

		// Colours are literal black on white, never theme tokens. A QR code
		// depends on contrast between modules and background in this exact
		// polarity; inheriting a dark-mode palette would invert it, and many
		// scanners reject an inverted code. Do not "fix" this to match the
		// site's theme.
		auto svg = std::format(
		  R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {0} {0}" role="img" aria-label="{1}">)"
		  R"(<rect width="{0}" height="{0}" fill="#fff"/>)",
		  side,
		  escape_attribute(aria_label));

		for(int r = 0; r < m.size(); ++r)
		{
			for(int c = 0; c < m.size(); ++c)
			{
				if(m.dark(r, c))
				{
					std::format_to(std::back_inserter(svg),
					               R"(<rect x="{}" y="{}" width="1" height="1" fill="#000"/>)",
					               c + quiet_zone,
					               r + quiet_zone);
				}
			}
		}

		svg += "</svg>";
		return svg;
	}
} // namespace qr
