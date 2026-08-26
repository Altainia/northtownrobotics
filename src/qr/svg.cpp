#include "qr/svg.hpp"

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
		// Beyond the classic four (&, <, >, ") this also neutralises =, '
		// and ` — the characters that matter if a future edit ever quotes
		// the attribute differently, or drops quoting altogether the way
		// bare HTML attributes allow. Without escaping '=' in particular,
		// an embedded "name=" fragment sits inert inside a properly
		// quoted value today, but is exactly the kind of thing a later,
		// less careful concatenation turns into a real second attribute —
		// escaping it here means that mistake is caught in isolation
		// rather than relying on every future caller to quote correctly.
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
					case '\'':
						out += "&#39;";
						break;
					case '=':
						out += "&#61;";
						break;
					case '`':
						out += "&#96;";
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

		const matrix   m    = finalize(*encoded);
		const int      side = m.size() + 2 * quiet_zone;
		const std::string side_str = std::to_string(side);

		std::string svg;
		svg += "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 ";
		svg += side_str;
		svg += " ";
		svg += side_str;
		svg += "\" role=\"img\" aria-label=\"";
		svg += escape_attribute(aria_label);
		svg += "\">";

		// Colours are literal black on white, never theme tokens. A QR
		// code depends on contrast between modules and background in this
		// exact polarity; inheriting a dark-mode palette would invert it,
		// and many scanners reject an inverted code. Do not "fix" this to
		// match the site's theme.
		svg += "<rect width=\"";
		svg += side_str;
		svg += "\" height=\"";
		svg += side_str;
		svg += "\" fill=\"#fff\"/>";

		for(int r = 0; r < m.size(); ++r)
		{
			for(int c = 0; c < m.size(); ++c)
			{
				if(!m.dark(r, c))
				{
					continue;
				}
				svg += "<rect x=\"";
				svg += std::to_string(c + quiet_zone);
				svg += "\" y=\"";
				svg += std::to_string(r + quiet_zone);
				svg += "\" width=\"1\" height=\"1\" fill=\"#000\"/>";
			}
		}

		svg += "</svg>";
		return svg;
	}
} // namespace qr
