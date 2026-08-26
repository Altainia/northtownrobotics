#pragma once

#include <expected>
#include <string>

#include "qr/encoder.hpp"

namespace qr
{
	// Renders `text` as a QR symbol and returns it as a self-contained
	// inline SVG string: no data: URI, no file, no route. The token this
	// carries is a full account-takeover secret, so it must never become a
	// URL or reach a log — inline SVG is the only form it is allowed to
	// take on the page.
	//
	// `aria_label` becomes the SVG's accessible name (role="img" plus
	// aria-label) and is escaped before being placed in the attribute, so
	// a future caller that builds the label by concatenation cannot break
	// out of it.
	//
	// A refused input (see qr::encode_error) produces no SVG at all — never
	// an empty or partial image. An unscannable code on screen with
	// nothing saying so is worse than no code.
	std::expected<std::string, encode_error> svg_for(const std::string& text, const std::string& aria_label);
} // namespace qr
