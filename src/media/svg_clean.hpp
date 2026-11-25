#pragma once

#include <cstddef>
#include <string_view>

#include "media/upload_guard.hpp"

namespace media
{
	// 1 MB. On top of max_upload_bytes: a logo or a drawing is a few
	// kilobytes, and an SVG this large is either generated data or an attempt
	// to make the parser do a great deal of work.
	inline constexpr std::size_t max_svg_bytes = 1024 * 1024;

	// Parses an SVG with libxml2 and rebuilds it from a fixed allow-list of
	// elements and attributes, the way strip_png rebuilds a PNG from the
	// chunks it keeps. Reached through strip_metadata, never directly by a
	// caller outside media/: type is decided by sniff.
	//
	// THIS IS NOT THE SECURITY BOUNDARY. The CSP on every media response
	// (default-src 'none'; style-src 'unsafe-inline'; sandbox, plus nosniff)
	// is what makes a served SVG inert, and nothing here may be a reason to
	// weaken it. The cleaner is a second layer, and the metadata stripper:
	// Inkscape writes the local path of the file it exported (which carries a
	// username) into sodipodi:docname and inkscape:export-filename.
	//
	// Refused, with a sentence naming the rule: over max_svg_bytes, over
	// 20,000 elements, nested over 64 deep, any DOCTYPE, anything that is not
	// well-formed XML, a root that is not <svg> in the SVG namespace, any
	// script element (in any namespace) or on* attribute, and an SVG with
	// nothing drawable left after cleaning.
	//
	// Dropped silently: editor metadata, every element or attribute outside
	// the SVG and xlink namespaces, comments, processing instructions, any
	// href that is not a same-document fragment, and CSS url() references
	// that are not one either.
	//
	// Dropped with a note in strip_result::notes, because a person would see
	// that it is gone: embedded pictures, foreignObject, animations, fonts
	// (including @font-face), and links (whose children are kept). Each note
	// appears once, in the order first met.
	//
	// The output is UTF-8 with no XML declaration, and cleaning it again
	// yields the same bytes and no notes.
	strip_result clean_svg(std::string_view input);
} // namespace media
