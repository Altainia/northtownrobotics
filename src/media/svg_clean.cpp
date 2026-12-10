#include "svg_clean.hpp"

#include <libxml/parser.h>
#include <libxml/tree.h>
#include <libxml/xmlerror.h>
#include <libxml/xmlsave.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "text.hpp"

namespace media
{
	namespace
	{
		constexpr std::string_view svg_namespace   = "http://www.w3.org/2000/svg";
		constexpr std::string_view xlink_namespace = "http://www.w3.org/1999/xlink";
		constexpr std::string_view xml_namespace   = "http://www.w3.org/XML/1998/namespace";

		constexpr std::size_t max_elements = 20'000;
		constexpr std::size_t max_depth    = 64;
		// How deep @media, @supports and @keyframes blocks may nest inside a
		// style sheet. A logo needs one or two; the limit is what keeps the
		// recursion over them, and the rescan of each level's block, bounded.
		constexpr std::size_t max_css_depth = 16;

		constexpr std::string_view too_large_sentence = "That SVG is larger than 1 MB, which is the limit for an SVG.";
		constexpr std::string_view too_many_sentence =
		  "That SVG has more than 20,000 elements, which is more than the site accepts.";
		constexpr std::string_view too_deep_sentence =
		  "That SVG nests its elements more than 64 deep, which is more than the site accepts.";
		constexpr std::string_view doctype_sentence =
		  "That SVG has a DOCTYPE, which the site does not accept. Export it again as plain SVG.";
		constexpr std::string_view css_too_deep_sentence =
		  "That SVG nests its style rules more than 16 deep, which is more than the site accepts.";
		constexpr std::string_view not_svg_sentence =
		  "That file is not an SVG: its outermost element is not <svg> in the SVG namespace.";
		constexpr std::string_view script_sentence  = "This SVG contains script, which the site does not accept.";
		constexpr std::string_view nothing_sentence = "Nothing drawable was left after cleaning.";

		constexpr std::string_view picture_note   = "an embedded picture";
		constexpr std::string_view web_note       = "embedded web content";
		constexpr std::string_view animation_note = "an animation";
		constexpr std::string_view font_note      = "a font";
		constexpr std::string_view link_note      = "a link";

		strip_result refuse(std::string_view sentence)
		{
			return {{}, std::string{sentence}, {}};
		}

		std::string_view view(const xmlChar* text)
		{
			return text == nullptr ? std::string_view{} : std::string_view{reinterpret_cast<const char*>(text)};
		}

		const xmlChar* xml(std::string_view text)
		{
			// Every caller passes a literal or a std::string's data(), both
			// NUL-terminated.
			return reinterpret_cast<const xmlChar*>(text.data());
		}

		std::string_view namespace_of(const xmlNode* node)
		{
			return node->ns == nullptr ? std::string_view{} : view(node->ns->href);
		}

		std::string_view namespace_of(const xmlAttr* attribute)
		{
			return attribute->ns == nullptr ? std::string_view{} : view(attribute->ns->href);
		}

		// ── CSS ─────────────────────────────────────────────────────────────
		//
		// A small tokeniser, not a regex: it knows strings, comments and
		// escapes, which are exactly what a regex over CSS gets wrong.
		// `u\72l(` is url( spelled with an escape, `url/**/(` is url( with a
		// comment in it, and `"url(x)"` is a string that only looks like one.
		// It does not validate CSS; what it does not understand it leaves in
		// place, because the CSP, not this, is what stops a fetch.

		bool is_css_space(char c)
		{
			return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
		}

		bool is_name_char(char c)
		{
			const auto u = static_cast<unsigned char>(c);
			return std::isalnum(u) != 0 || c == '-' || c == '_' || u >= 0x80;
		}

		bool is_hex(char c)
		{
			return std::isxdigit(static_cast<unsigned char>(c)) != 0;
		}

		unsigned long hex_value(char c)
		{
			const auto lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			return lower >= 'a' ? static_cast<unsigned long>(lower - 'a' + 10) : static_cast<unsigned long>(lower - '0');
		}

		bool is_css_newline(char c)
		{
			return c == '\n' || c == '\r' || c == '\f';
		}

		// `at` is on a quote. The index just past the closing one; for an
		// unterminated string, the index of the unescaped newline that ends it
		// (CSS's bad-string rule: a browser stops the string there and reads
		// what follows the newline as CSS again), or the end of the text.
		// Escapes are skipped, so an escaped quote or newline does not end it.
		std::size_t skip_string(std::string_view css, std::size_t at)
		{
			const char quote = css[at];
			for(std::size_t i = at + 1; i < css.size(); ++i)
			{
				if(css[i] == '\\')
				{
					++i;
				}
				else if(css[i] == quote)
				{
					return i + 1;
				}
				else if(is_css_newline(css[i]))
				{
					return i;
				}
			}
			return css.size();
		}

		// `at` is on a backslash. Appends what the escape stands for, ASCII
		// lowercased (anything above ASCII as one byte that is no letter), and
		// returns the index past it: up to six hex digits and one whitespace,
		// or the next character itself.
		std::size_t consume_escape(std::string_view css, std::size_t at, std::string& out)
		{
			std::size_t i = at + 1;
			if(i >= css.size())
			{
				return i;
			}
			if(is_hex(css[i]))
			{
				unsigned long code   = 0;
				std::size_t   digits = 0;
				while(i < css.size() && digits < 6 && is_hex(css[i]))
				{
					code = code * 16 + hex_value(css[i]);
					++i;
					++digits;
				}
				if(i < css.size() && css[i] == '\r' && i + 1 < css.size() && css[i + 1] == '\n')
				{
					i += 2;
				}
				else if(i < css.size() && is_css_space(css[i]))
				{
					++i;
				}
				out.push_back(code < 0x80 ? static_cast<char>(std::tolower(static_cast<int>(code))) : '\x80');
				return i;
			}
			out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(css[i]))));
			return i + 1;
		}

		// A run of name characters and escapes starting at `at`, decoded and
		// ASCII lowercased into `name`. Returns the index past it.
		std::size_t read_name(std::string_view css, std::size_t at, std::string& name)
		{
			std::size_t i = at;
			while(i < css.size())
			{
				if(is_name_char(css[i]))
				{
					name.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(css[i]))));
					++i;
				}
				else if(css[i] == '\\' && i + 1 < css.size() && css[i + 1] != '\n')
				{
					i = consume_escape(css, i, name);
				}
				else
				{
					break;
				}
			}
			return i;
		}

		// `at` is on a name character or a backslash. The index past the whole
		// name there, or, when that name is `url` (escapes decoded, any case)
		// with "(" straight after it and no quote after the "(" and its
		// spaces, past the whole url token: CSS Syntax §4.3.6 reads an
		// unquoted url( to its ")" (escapes honoured), and a quote, "(" or
		// "/*" inside it is text — a bad url, never a string or a comment.
		// Every scanner here steps over names with this, so none of them
		// reads a quote inside url(#a') as opening a string a browser never
		// opens (review #12). `at` itself when no name starts there.
		std::size_t skip_name(std::string_view css, std::size_t at)
		{
			std::string name;
			const auto  end = read_name(css, at, name);
			if(end == at || name != "url" || end >= css.size() || css[end] != '(')
			{
				return end;
			}
			auto i = end + 1;
			while(i < css.size() && is_css_space(css[i]))
			{
				++i;
			}
			if(i < css.size() && (css[i] == '"' || css[i] == '\''))
			{
				// url("…") is a function holding a string, read as one.
				return end;
			}
			std::string ignored;
			while(i < css.size() && css[i] != ')')
			{
				if(css[i] == '\\' && i + 1 < css.size() && css[i + 1] != '\n')
				{
					i = consume_escape(css, i, ignored);
				}
				else
				{
					++i;
				}
			}
			return i < css.size() ? i + 1 : i;
		}

		// CSS Syntax §3.3's preprocessing: CRLF, a lone CR and FF each become
		// one LF. After it the tokeniser only ever meets "\n", so a backslash
		// before a newline is one escape by construction — never an escaped
		// "\r" followed by a "\n" that ends the string, which is how
		// `'a\<CR><LF>'` once hid the url() after it. XML has already done this
		// for literal line breaks; &#13; and &#12; arrive here untouched.
		std::string normalised_newlines(std::string_view css)
		{
			std::string out;
			out.reserve(css.size());
			for(std::size_t i = 0; i < css.size(); ++i)
			{
				if(css[i] == '\r')
				{
					out.push_back('\n');
					if(i + 1 < css.size() && css[i + 1] == '\n')
					{
						++i;
					}
				}
				else
				{
					out.push_back(css[i] == '\f' ? '\n' : css[i]);
				}
			}
			return out;
		}

		// Every comment becomes one space, so that `url/**/(` reads as
		// `url (` — which reference_leaves_document treats as url( — and two
		// tokens a comment separated stay separate. Strings are copied whole:
		// a /* inside one is text.
		//
		// Newlines are normalised first (normalised_newlines). This is the
		// entry point for every CSS text the cleaner reads — a style
		// attribute, a <style> element, a presentation attribute's value — so
		// nothing after it sees a CR or an FF, and the cleaned output carries
		// the normalised text.
		std::string without_comments(std::string_view raw)
		{
			const auto  normalised = normalised_newlines(raw);
			const auto  css        = std::string_view{normalised};
			std::string out;
			out.reserve(css.size());
			std::size_t i = 0;
			while(i < css.size())
			{
				if(css[i] == '"' || css[i] == '\'')
				{
					const auto end = skip_string(css, i);
					out.append(css.substr(i, end - i));
					i = end;
				}
				else if(const auto name_end = skip_name(css, i); name_end > i)
				{
					out.append(css.substr(i, name_end - i));
					i = name_end;
				}
				else if(css[i] == '\\' && i + 1 < css.size())
				{
					out.append(css.substr(i, 2));
					i += 2;
				}
				else if(css.substr(i, 2) == "/*")
				{
					const auto close = css.find("*/", i + 2);
					i                = close == std::string_view::npos ? css.size() : close + 2;
					out.push_back(' ');
				}
				else
				{
					out.push_back(css[i]);
					++i;
				}
			}
			return out;
		}

		// The target of a url( or src( whose "(" is at `open`: a string's
		// contents, or the unquoted text up to ")", escapes decoded, trimmed.
		// `end` is set to where scanning resumes: past the string (or at the
		// newline that ends a bad one), or past the ")". Resuming there, not
		// at the function name, is what keeps "url(#url(#url(#…" linear.
		std::string reference_target(std::string_view css, std::size_t open, std::size_t& end)
		{
			std::size_t i = open + 1;
			while(i < css.size() && is_css_space(css[i]))
			{
				++i;
			}
			std::string target;
			if(i < css.size() && (css[i] == '"' || css[i] == '\''))
			{
				const char quote = css[i];
				for(++i; i < css.size() && css[i] != quote && !is_css_newline(css[i]);)
				{
					if(css[i] == '\\')
					{
						i = consume_escape(css, i, target);
					}
					else
					{
						target.push_back(css[i++]);
					}
				}
				end = i < css.size() && css[i] == quote ? i + 1 : i;
				return target;
			}
			while(i < css.size() && css[i] != ')')
			{
				if(css[i] == '\\')
				{
					i = consume_escape(css, i, target);
				}
				else
				{
					target.push_back(css[i++]);
				}
			}
			end = i < css.size() ? i + 1 : i;
			return text::trim_copy(target);
		}

		// Whether this CSS (comments already removed) names anything outside
		// the document: a url( or src( whose target is not "#fragment", a
		// function that takes a URL as a string (image-set and friends), or
		// one of the old script-binding properties.
		bool reference_leaves_document(std::string_view css)
		{
			std::size_t i = 0;
			while(i < css.size())
			{
				const char c = css[i];
				if(c == '"' || c == '\'')
				{
					i = skip_string(css, i);
					continue;
				}
				if(!is_name_char(c) && c != '\\')
				{
					++i;
					continue;
				}
				std::string name;
				const auto  end = read_name(css, i, name);
				if(end == i)
				{
					++i;
					continue;
				}
				if(name == "behavior" || name == "-moz-binding")
				{
					return true;
				}
				auto open = end;
				while(open < css.size() && is_css_space(css[open]))
				{
					++open;
				}
				if(open < css.size() && css[open] == '(')
				{
					if(name == "url" || name == "src")
					{
						std::size_t after = open + 1;
						if(!reference_target(css, open, after).starts_with('#'))
						{
							return true;
						}
						i = after;
						continue;
					}
					else if(name.ends_with("image-set") || name == "image" || name == "cross-fade" || name == "element" ||
					        name == "expression")
					{
						return true;
					}
				}
				i = end;
			}
			return false;
		}

		// The index of the "}" matching the "{" at `open`, or the end.
		std::size_t matching_brace(std::string_view css, std::size_t open)
		{
			int depth = 0;
			for(std::size_t i = open; i < css.size();)
			{
				if(css[i] == '"' || css[i] == '\'')
				{
					i = skip_string(css, i);
					continue;
				}
				if(const auto name_end = skip_name(css, i); name_end > i)
				{
					i = name_end;
					continue;
				}
				if(css[i] == '\\')
				{
					i += 2;
					continue;
				}
				if(css[i] == '{')
				{
					++depth;
				}
				else if(css[i] == '}' && --depth == 0)
				{
					return i;
				}
				++i;
			}
			return css.size();
		}

		// The first of `stops` at bracket depth zero from `at`, outside
		// strings, or the end.
		std::size_t find_top_level(std::string_view css, std::size_t at, std::string_view stops)
		{
			int depth = 0;
			for(std::size_t i = at; i < css.size();)
			{
				const char c = css[i];
				if(c == '"' || c == '\'')
				{
					i = skip_string(css, i);
					continue;
				}
				if(const auto name_end = skip_name(css, i); name_end > i)
				{
					i = name_end;
					continue;
				}
				if(c == '\\')
				{
					i += 2;
					continue;
				}
				if(depth == 0 && stops.find(c) != std::string_view::npos)
				{
					return i;
				}
				if(c == '(' || c == '[' || c == '{')
				{
					++depth;
				}
				else if((c == ')' || c == ']' || c == '}') && depth > 0)
				{
					--depth;
				}
				++i;
			}
			return css.size();
		}

		std::string at_rule_name(std::string_view css, std::size_t at)
		{
			std::string name;
			read_name(css, at + 1, name);
			return name;
		}

		// A declaration list (a style attribute, or a rule's block): every
		// declaration that names something outside the document is removed,
		// and so is any at-rule in it (nesting puts none there that a logo
		// needs). The separators between the declarations kept are kept.
		std::string clean_declarations(std::string_view css, bool& removed_font)
		{
			std::vector<std::string_view> kept;
			std::size_t                   at = 0;
			while(true)
			{
				const auto end         = find_top_level(css, at, ";");
				const auto declaration = css.substr(at, end - at);
				const auto trimmed     = text::trim(declaration);
				if(trimmed.starts_with('@'))
				{
					removed_font = removed_font || at_rule_name(trimmed, 0) == "font-face";
				}
				else if(!reference_leaves_document(declaration))
				{
					kept.push_back(declaration);
				}
				if(end >= css.size())
				{
					break;
				}
				at = end + 1;
			}
			std::string out;
			for(std::size_t i = 0; i < kept.size(); ++i)
			{
				if(i > 0)
				{
					out.push_back(';');
				}
				out.append(kept[i]);
			}
			return out;
		}

		// A style sheet (a <style> element's text, or a grouping at-rule's
		// block). @import and @font-face are removed (@font-face noted by the
		// caller, as "a font"); @media, @supports and @keyframes keep their
		// blocks, cleaned the same way; every other at-rule is removed,
		// because none of them draws anything.
		//
		// `depth` is how many grouping blocks enclose `css`; past
		// max_css_depth this sets `too_deep` and stops, and the caller refuses
		// the file.
		std::string clean_rules(std::string_view css, bool& removed_font, std::size_t depth, bool& too_deep)
		{
			std::string out;
			if(depth > max_css_depth)
			{
				too_deep = true;
				return out;
			}
			std::size_t i = 0;
			while(i < css.size() && !too_deep)
			{
				if(is_css_space(css[i]))
				{
					out.push_back(css[i++]);
					continue;
				}
				if(css[i] == '}' || css[i] == ';')
				{
					// A stray terminator, which a browser would skip.
					++i;
					continue;
				}
				const auto start   = i;
				const bool at_rule = css[i] == '@';
				const auto stop    = find_top_level(css, i, at_rule ? ";{" : "{");
				const auto prelude = css.substr(i, stop - i);
				if(stop >= css.size())
				{
					// A rule with no block: an @import, or something
					// unfinished. Nothing in it is drawn.
					break;
				}
				if(css[stop] == ';')
				{
					i = stop + 1;
					continue;
				}
				const auto close = matching_brace(css, stop);
				const auto block = css.substr(stop + 1, close - stop - 1);
				// A block the text ends inside is closed by the end, as a
				// browser closes it. No "}" is added for it: a string that
				// ran to the end could hold the one added, and each cleaning
				// would then add another.
				const std::string_view closing = close == css.size() ? "" : "}";
				i                              = close == css.size() ? close : close + 1;
				if(reference_leaves_document(prelude))
				{
					continue;
				}
				if(at_rule)
				{
					const auto name = at_rule_name(css, start);
					if(name == "font-face")
					{
						removed_font = true;
					}
					else if(name == "media" || name == "supports" || name.ends_with("keyframes"))
					{
						out.append(prelude);
						out.push_back('{');
						out.append(clean_rules(block, removed_font, depth + 1, too_deep));
						out.append(closing);
					}
					continue;
				}
				out.append(prelude);
				out.push_back('{');
				out.append(clean_declarations(block, removed_font));
				out.append(closing);
			}
			return out;
		}

		// ── The allow-lists ─────────────────────────────────────────────────

		bool is_kept_element(std::string_view name)
		{
			static const std::unordered_set<std::string_view> kept{
			  // The spec's list.
			  "svg", "g", "defs", "symbol", "use", "title", "desc", "path", "rect", "circle", "ellipse", "line",
			  "polyline", "polygon", "text", "tspan", "linearGradient", "radialGradient", "stop", "clipPath", "mask",
			  "pattern", "marker", "style",
			  // DOMPurify's svgFilters list, and the <filter> that holds them
			  // (in DOMPurify's svg list): the primitives are useless without
			  // it. feImage is here because its only reference is href, and
			  // href is kept only as a same-document fragment.
			  "filter", "feBlend", "feColorMatrix", "feComponentTransfer", "feComposite", "feConvolveMatrix",
			  "feDiffuseLighting", "feDisplacementMap", "feDistantLight", "feDropShadow", "feFlood", "feFuncA",
			  "feFuncB", "feFuncG", "feFuncR", "feGaussianBlur", "feImage", "feMerge", "feMergeNode", "feMorphology",
			  "feOffset", "fePointLight", "feSpecularLighting", "feSpotLight", "feTile", "feTurbulence",
			  // From DOMPurify's svg list, beyond the spec's, because dropping
			  // them would silently lose visible content: Illustrator wraps
			  // all of its artwork in a <switch>, and <textPath> is text.
			  "switch", "textPath"};
			return kept.contains(name);
		}

		// DOMPurify's svg and svgFilters attribute profiles, in SVG's real
		// (case-sensitive) spelling, less what is removed below.
		//
		// Removed from DOMPurify's profile, each for its reason:
		//   href, xlink:href — kept only as a same-document fragment, by
		//     copy_attribute's own rule, never by this list.
		//   color-profile — names an ICC profile, which can be a URL.
		//   attributeName, attributeType, begin, by, dur, end, from, to,
		//     accumulate, additive, calcMode, keyPoints, keySplines,
		//     keyTimes, repeatCount, repeatDur, restart, min, max — animation
		//     timing; every animation element is dropped, and begin/end can
		//     name events.
		//   accent-height, ascent, glyph-name, glyphRef, g1, g2, horiz-adv-x,
		//     k (on hkern), kerning, local, u1, u2, unicode, vert-adv-y,
		//     vert-origin-x, vert-origin-y — font and glyph attributes; every
		//     font element is dropped.
		//   tabindex — a served SVG is sandboxed and never focusable content.
		//   xmlns, xmlns:xlink, xml:id, xlink:title — namespaces are declared
		//     by the rebuild itself; xml:id duplicates id; xlink:title only
		//     labels a link, and links are unwrapped.
		//   zoomAndPan — a viewer control, deprecated, with no effect on an
		//     <img>.
		bool is_kept_attribute(std::string_view name)
		{
			static const std::unordered_set<std::string_view> kept{"alignment-baseline",
			                                                       "amplitude",
			                                                       "azimuth",
			                                                       "baseFrequency",
			                                                       "baseline-shift",
			                                                       "bias",
			                                                       "class",
			                                                       "clip",
			                                                       "clip-path",
			                                                       "clip-rule",
			                                                       "clipPathUnits",
			                                                       "color",
			                                                       "color-interpolation",
			                                                       "color-interpolation-filters",
			                                                       "color-rendering",
			                                                       "cx",
			                                                       "cy",
			                                                       "d",
			                                                       "diffuseConstant",
			                                                       "direction",
			                                                       "display",
			                                                       "divisor",
			                                                       "dominant-baseline",
			                                                       "dx",
			                                                       "dy",
			                                                       "edgeMode",
			                                                       "elevation",
			                                                       "enable-background",
			                                                       "exponent",
			                                                       "fill",
			                                                       "fill-opacity",
			                                                       "fill-rule",
			                                                       "filter",
			                                                       "filterUnits",
			                                                       "flood-color",
			                                                       "flood-opacity",
			                                                       "font-family",
			                                                       "font-size",
			                                                       "font-size-adjust",
			                                                       "font-stretch",
			                                                       "font-style",
			                                                       "font-variant",
			                                                       "font-weight",
			                                                       "fr",
			                                                       "fx",
			                                                       "fy",
			                                                       "gradientTransform",
			                                                       "gradientUnits",
			                                                       "height",
			                                                       "id",
			                                                       "image-rendering",
			                                                       "in",
			                                                       "in2",
			                                                       "intercept",
			                                                       "isolation",
			                                                       "k1",
			                                                       "k2",
			                                                       "k3",
			                                                       "k4",
			                                                       "kernelMatrix",
			                                                       "kernelUnitLength",
			                                                       "lang",
			                                                       "lengthAdjust",
			                                                       "letter-spacing",
			                                                       "lighting-color",
			                                                       "limitingConeAngle",
			                                                       "marker-end",
			                                                       "marker-mid",
			                                                       "marker-start",
			                                                       "markerHeight",
			                                                       "markerUnits",
			                                                       "markerWidth",
			                                                       "mask",
			                                                       "maskContentUnits",
			                                                       "maskUnits",
			                                                       "media",
			                                                       "method",
			                                                       "mix-blend-mode",
			                                                       "mode",
			                                                       "numOctaves",
			                                                       "offset",
			                                                       "opacity",
			                                                       "operator",
			                                                       "order",
			                                                       "orient",
			                                                       "overflow",
			                                                       "paint-order",
			                                                       "path",
			                                                       "pathLength",
			                                                       "patternContentUnits",
			                                                       "patternTransform",
			                                                       "patternUnits",
			                                                       "points",
			                                                       "pointsAtX",
			                                                       "pointsAtY",
			                                                       "pointsAtZ",
			                                                       "preserveAlpha",
			                                                       "preserveAspectRatio",
			                                                       "primitiveUnits",
			                                                       "r",
			                                                       "radius",
			                                                       "refX",
			                                                       "refY",
			                                                       "result",
			                                                       "rotate",
			                                                       "rx",
			                                                       "ry",
			                                                       "scale",
			                                                       "seed",
			                                                       "shape-rendering",
			                                                       "side",
			                                                       "slope",
			                                                       "spacing",
			                                                       "specularConstant",
			                                                       "specularExponent",
			                                                       "spreadMethod",
			                                                       "startOffset",
			                                                       "stdDeviation",
			                                                       "stitchTiles",
			                                                       "stop-color",
			                                                       "stop-opacity",
			                                                       "stroke",
			                                                       "stroke-dasharray",
			                                                       "stroke-dashoffset",
			                                                       "stroke-linecap",
			                                                       "stroke-linejoin",
			                                                       "stroke-miterlimit",
			                                                       "stroke-opacity",
			                                                       "stroke-width",
			                                                       "style",
			                                                       "surfaceScale",
			                                                       "systemLanguage",
			                                                       "tableValues",
			                                                       "targetX",
			                                                       "targetY",
			                                                       "text-anchor",
			                                                       "text-decoration",
			                                                       "text-rendering",
			                                                       "textLength",
			                                                       "transform",
			                                                       "transform-origin",
			                                                       "type",
			                                                       "values",
			                                                       "vector-effect",
			                                                       "version",
			                                                       "viewBox",
			                                                       "visibility",
			                                                       "width",
			                                                       "word-spacing",
			                                                       "writing-mode",
			                                                       "x",
			                                                       "x1",
			                                                       "x2",
			                                                       "xChannelSelector",
			                                                       "y",
			                                                       "y1",
			                                                       "y2",
			                                                       "yChannelSelector",
			                                                       "z"};
			return kept.contains(name);
		}

		// Not drawn where they stand: their contents are drawn, if at all,
		// only by reference from elsewhere.
		bool is_reference_only(std::string_view name)
		{
			static const std::unordered_set<std::string_view> names{
			  "defs",           "symbol",         "clipPath", "mask",  "pattern", "marker",
			  "linearGradient", "radialGradient", "filter",   "style", "title",   "desc"};
			return names.contains(name);
		}

		bool is_shape(std::string_view name)
		{
			static const std::unordered_set<std::string_view> names{"path", "rect",     "circle", "ellipse",
			                                                        "line", "polyline", "polygon"};
			return names.contains(name);
		}

		enum class fate
		{
			keep,
			unwrap, // drop the element, keep its children
			drop,   // drop the element and everything in it
		};

		struct verdict
		{
			fate             what{fate::drop};
			std::string_view note;
		};

		verdict verdict_for(const xmlNode* element)
		{
			if(namespace_of(element) != svg_namespace)
			{
				// Every other namespace: sodipodi:*, inkscape:*, rdf:*, dc:*,
				// cc:*, Illustrator's i:*, and anything else an editor writes.
				return {};
			}
			const auto name = view(element->name);
			if(is_kept_element(name))
			{
				return {fate::keep, {}};
			}
			if(name == "image")
			{
				// An embedded raster carries its own camera details, and
				// re-stripping it inside an SVG is not worth its own parser.
				return {fate::drop, picture_note};
			}
			if(name == "foreignObject")
			{
				return {fate::drop, web_note};
			}
			if(name == "animate" || name == "animateTransform" || name == "animateMotion" || name == "set" ||
			   name == "animateColor")
			{
				// Where href-retargeting script vectors live.
				return {fate::drop, animation_note};
			}
			if(name == "font" || name == "font-face")
			{
				return {fate::drop, font_note};
			}
			if(name == "a")
			{
				return {fate::unwrap, link_note};
			}
			// metadata, and any SVG element not listed (view, cursor, mpath,
			// the glyph elements outside a font): nothing a logo draws.
			return {};
		}

		// ── The survey: limits and refusals, over the whole parsed tree ────

		struct survey
		{
			std::size_t elements{0};
			bool        too_deep{false};
			bool        script{false};
		};

		void survey_element(const xmlNode* element, std::size_t depth, survey& found)
		{
			++found.elements;
			if(depth > max_depth)
			{
				found.too_deep = true;
				return;
			}
			// In any namespace or none: a file with script in it was not made
			// for a web page, wherever the script sits.
			if(view(element->name) == "script")
			{
				found.script = true;
			}
			for(const xmlAttr* attribute = element->properties; attribute != nullptr; attribute = attribute->next)
			{
				const auto name = view(attribute->name);
				if(name.size() > 2 && text::istarts_with(name, "on"))
				{
					found.script = true;
				}
			}
			for(const xmlNode* child = element->children; child != nullptr; child = child->next)
			{
				if(found.elements > max_elements || found.too_deep)
				{
					return;
				}
				if(child->type == XML_ELEMENT_NODE)
				{
					survey_element(child, depth + 1, found);
				}
			}
		}

		// ── The rebuild ─────────────────────────────────────────────────────

		struct xml_string_deleter
		{
			void operator()(xmlChar* text) const { xmlFree(text); }
		};

		std::string attribute_value(const xmlAttr* attribute)
		{
			const std::unique_ptr<xmlChar, xml_string_deleter> value{
			  xmlNodeListGetString(attribute->doc, attribute->children, 1)};
			return std::string{view(value.get())};
		}

		struct context
		{
			bool reference_only{false};
			bool in_text{false};
		};

		class rebuild
		{
		public:
			explicit rebuild(xmlDoc* out): m_out{out} {}

			void root(const xmlNode* source)
			{
				auto* const node = xmlNewDocNode(m_out, nullptr, xml("svg"), nullptr);
				xmlDocSetRootElement(m_out, node);
				m_root = node;
				m_svg  = xmlNewNs(node, xml(svg_namespace), nullptr);
				xmlSetNs(node, m_svg);
				fill(source, node, {});
			}

			bool drawable() const { return m_drawable; }

			bool css_too_deep() const { return m_css_too_deep; }

			std::vector<std::string> take_notes() { return std::move(m_notes); }

		private:
			void note(std::string_view what)
			{
				if(std::ranges::find(m_notes, what) == m_notes.end())
				{
					m_notes.emplace_back(what);
				}
			}

			xmlNs* xlink()
			{
				if(m_xlink == nullptr)
				{
					// Declared on the root, and only once a kept attribute
					// uses it.
					m_xlink = xmlNewNs(m_root, xml(xlink_namespace), xml("xlink"));
				}
				return m_xlink;
			}

			// The attributes, then the children, of `source` onto `node`.
			void fill(const xmlNode* source, xmlNode* node, context within)
			{
				const auto name = view(source->name);
				bool       references_something{false};
				for(const xmlAttr* attribute = source->properties; attribute != nullptr; attribute = attribute->next)
				{
					references_something = copy_attribute(attribute, node) || references_something;
				}

				context inner        = within;
				inner.reference_only = within.reference_only || is_reference_only(name);
				inner.in_text        = within.in_text || name == "text";
				if(!inner.reference_only && (is_shape(name) || (name == "use" && references_something)))
				{
					m_drawable = true;
				}

				if(name == "style")
				{
					std::string css;
					for(const xmlNode* child = source->children; child != nullptr; child = child->next)
					{
						if(child->type == XML_TEXT_NODE || child->type == XML_CDATA_SECTION_NODE)
						{
							css += view(child->content);
						}
					}
					bool       removed_font = false;
					const auto cleaned      = clean_rules(without_comments(css), removed_font, 0, m_css_too_deep);
					if(removed_font)
					{
						note(font_note);
					}
					if(!text::is_blank(cleaned))
					{
						xmlAddChild(node, xmlNewDocText(m_out, xml(cleaned)));
					}
					return;
				}
				children(source, node, inner);
			}

			void children(const xmlNode* source, xmlNode* node, context within)
			{
				for(const xmlNode* child = source->children; child != nullptr; child = child->next)
				{
					if(child->type == XML_TEXT_NODE || child->type == XML_CDATA_SECTION_NODE)
					{
						const auto content = view(child->content);
						if(within.in_text && !within.reference_only && !text::is_blank(content))
						{
							m_drawable = true;
						}
						xmlAddChild(node, xmlNewDocText(m_out, child->content));
						continue;
					}
					if(child->type != XML_ELEMENT_NODE)
					{
						// Comments, processing instructions, and nothing else
						// a document without a DOCTYPE can hold.
						continue;
					}
					const auto what = verdict_for(child);
					if(!what.note.empty())
					{
						note(what.note);
					}
					if(what.what == fate::unwrap)
					{
						children(child, node, within);
					}
					else if(what.what == fate::keep)
					{
						auto* const copy = xmlNewDocNode(m_out, m_svg, child->name, nullptr);
						xmlAddChild(node, copy);
						fill(child, copy, within);
						if(view(child->name) == "style" && copy->children == nullptr)
						{
							// A style sheet with nothing left in it.
							xmlUnlinkNode(copy);
							xmlFreeNode(copy);
						}
					}
				}
			}

			// Copies `attribute` onto `node` when the allow-list keeps it.
			// Returns whether it was a kept href.
			bool copy_attribute(const xmlAttr* attribute, xmlNode* node)
			{
				const auto ns    = namespace_of(attribute);
				const auto name  = view(attribute->name);
				const auto value = attribute_value(attribute);

				if(name == "href" && (ns.empty() || ns == xlink_namespace))
				{
					// Only a same-document fragment. Not http:, javascript:,
					// data:, //host, a relative file, or " #x" with a space
					// a browser would trim before resolving it.
					if(!value.starts_with('#'))
					{
						return false;
					}
					xmlNewNsProp(node, ns.empty() ? nullptr : xlink(), attribute->name, xml(value));
					return true;
				}
				if(ns == xml_namespace)
				{
					// xml:space decides whether text keeps its spaces.
					if(name == "space" || name == "lang")
					{
						xmlNewNsProp(node, xmlSearchNsByHref(m_out, node, xml(xml_namespace)), attribute->name, xml(value));
					}
					return false;
				}
				if(!ns.empty() || !is_kept_attribute(name))
				{
					return false;
				}
				if(name == "style")
				{
					bool       removed_font = false;
					const auto cleaned      = clean_declarations(without_comments(value), removed_font);
					if(removed_font)
					{
						note(font_note);
					}
					if(!text::is_blank(cleaned))
					{
						xmlNewProp(node, attribute->name, xml(cleaned));
					}
					return false;
				}
				// fill="url(http://…)" and friends: presentation attributes
				// take CSS values, url() included.
				if(reference_leaves_document(without_comments(value)))
				{
					return false;
				}
				xmlNewProp(node, attribute->name, xml(value));
				return false;
			}

			xmlDoc*                  m_out;
			xmlNode*                 m_root{nullptr};
			xmlNs*                   m_svg{nullptr};
			xmlNs*                   m_xlink{nullptr};
			bool                     m_drawable{false};
			bool                     m_css_too_deep{false};
			std::vector<std::string> m_notes;
		};

		// ── libxml2 itself ──────────────────────────────────────────────────

		void initialise_libxml2()
		{
			// Uploads arrive on Wt's thread pool. xmlInitParser is documented
			// as needing to run once, before any thread parses.
			static std::once_flag once;
			std::call_once(once, [] { xmlInitParser(); });
		}

		struct parse_errors
		{
			bool any{false};
			int  first_line{0};
		};

		// libxml2's errors, collected here for the duration of one call and
		// never printed: the structured handler is per thread, so this does
		// not see, or silence, another thread's parse.
		class captured_errors
		{
		public:
			captured_errors()
			{
				xmlSetStructuredErrorFunc(&m_errors, [](void* sink, auto* error) {
					auto* const errors = static_cast<parse_errors*>(sink);
					if(error != nullptr && error->level >= XML_ERR_ERROR && !errors->any)
					{
						errors->any        = true;
						errors->first_line = error->line;
					}
				});
			}
			~captured_errors() { xmlSetStructuredErrorFunc(nullptr, nullptr); }
			captured_errors(const captured_errors&)            = delete;
			captured_errors& operator=(const captured_errors&) = delete;

			const parse_errors& errors() const { return m_errors; }

		private:
			parse_errors m_errors;
		};

		struct doc_deleter
		{
			void operator()(xmlDoc* doc) const { xmlFreeDoc(doc); }
		};
		using doc_ptr = std::unique_ptr<xmlDoc, doc_deleter>;

		struct buffer_deleter
		{
			void operator()(xmlBuffer* buffer) const { xmlBufferFree(buffer); }
		};

		bool has_doctype(std::string_view input)
		{
			// Checked on the bytes, before the parser sees them, as well as on
			// the tree after: no entity declaration ever reaches libxml2, so
			// no expansion or external-entity question is ever asked of it.
			// "<!DOCTYPE" inside a comment or CDATA is refused too; a logo
			// has no reason to carry that text.
			constexpr std::string_view marker = "<!doctype";
			return std::ranges::search(input, marker, [](char a, char b) {
				       return std::tolower(static_cast<unsigned char>(a)) == b;
			       }).begin() != input.end();
		}

		std::string serialise(xmlDoc* doc)
		{
			const std::unique_ptr<xmlBuffer, buffer_deleter> buffer{xmlBufferCreate()};
			// No declaration; UTF-8, which is XML's default without one.
			auto* const save = xmlSaveToBuffer(buffer.get(), "UTF-8", XML_SAVE_NO_DECL);
			if(save == nullptr)
			{
				return {};
			}
			xmlSaveDoc(save, doc);
			xmlSaveClose(save);
			return std::string{reinterpret_cast<const char*>(xmlBufferContent(buffer.get())),
			                   static_cast<std::size_t>(xmlBufferLength(buffer.get()))};
		}
	} // namespace

	strip_result clean_svg(std::string_view input)
	{
		if(input.size() > max_svg_bytes)
		{
			return refuse(too_large_sentence);
		}
		if(has_doctype(input))
		{
			return refuse(doctype_sentence);
		}

		initialise_libxml2();
		const captured_errors capture;

		// XML_PARSE_NONET, and deliberately none of XML_PARSE_NOENT (entity
		// substitution), XML_PARSE_DTDLOAD, XML_PARSE_DTDATTR or
		// XML_PARSE_HUGE (which lifts the parser's own depth and size
		// limits). Not XML_PARSE_NOBLANKS either: whitespace inside <text>
		// and <tspan> is drawn.
		const doc_ptr parsed{
		  xmlReadMemory(input.data(), static_cast<int>(input.size()), nullptr, nullptr, XML_PARSE_NONET)};
		if(parsed == nullptr || capture.errors().any)
		{
			const auto line = std::max(capture.errors().first_line, 1);
			return refuse("That SVG is not well-formed XML (the first problem is on line " + std::to_string(line) +
			              "), so it could not be read.");
		}
		if(parsed->intSubset != nullptr || parsed->extSubset != nullptr)
		{
			return refuse(doctype_sentence);
		}

		const xmlNode* const source_root = xmlDocGetRootElement(parsed.get());
		if(source_root == nullptr)
		{
			return refuse(not_svg_sentence);
		}
		survey found;
		survey_element(source_root, 1, found);
		if(found.elements > max_elements)
		{
			return refuse(too_many_sentence);
		}
		if(found.too_deep)
		{
			return refuse(too_deep_sentence);
		}
		if(view(source_root->name) != "svg" || namespace_of(source_root) != svg_namespace)
		{
			return refuse(not_svg_sentence);
		}
		if(found.script)
		{
			return refuse(script_sentence);
		}

		const doc_ptr out{xmlNewDoc(xml("1.0"))};
		rebuild       built{out.get()};
		built.root(source_root);
		if(built.css_too_deep())
		{
			return refuse(css_too_deep_sentence);
		}
		if(!built.drawable())
		{
			return refuse(nothing_sentence);
		}
		auto bytes = serialise(out.get());
		if(bytes.empty())
		{
			return refuse(nothing_sentence);
		}
		return {std::move(bytes), {}, built.take_notes()};
	}
} // namespace media
