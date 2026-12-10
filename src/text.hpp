#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

// Small text utilities, shared rather than re-derived.
//
// Every function here existed two to eight times before this header did, in
// nine different files, in three different spellings. That is not a tidiness
// complaint: `is_blank` was written twice inside ONE class (task_db.cpp and
// task_db_collab.cpp are two halves of tasks::task_db), and the two copies of
// the slug rule disagreed with the comment that said they were different. A
// rule with several implementations is a rule that can drift, and the ones
// here decide whether a coach's typed field counts as blank and what a stored
// filename may contain.
//
// Header-only and inline, for the reason admin/editor_widgets.hpp gives about
// itself: the top-level CMakeLists globs src/*.cpp, but tests/CMakeLists.txt
// writes each target's sources out by hand, so a new translation unit would
// have to be added to dozens of test executables to buy nothing.
//
// No Wt, no project headers, nothing but the standard library — so this is
// includable from any module without dragging a dependency along, which is
// the objection upload_guard.cpp raised against reaching for paths::slugify.
namespace text
{
	// ── Character classification ──────────────────────────────────────────
	//
	// ASCII-only and locale-independent, deliberately. The nine call sites
	// this replaces all went through std::tolower / std::isspace, which are
	// locale-dependent: under a locale this process never sets today, but
	// which a future embedding could, they would start folding bytes these
	// callers do not expect. Every one of those callers is asking an ASCII
	// question — is this a slug character, is this field blank, is this
	// scheme "https" — so asking it in ASCII is both what they meant and one
	// less thing that can change underfoot.

	inline constexpr bool is_ascii_space(char c)
	{
		return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
	}

	inline constexpr bool is_ascii_digit(char c)
	{
		return c >= '0' && c <= '9';
	}

	inline constexpr bool is_ascii_alpha(char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
	}

	inline constexpr bool is_ascii_alnum(char c)
	{
		return is_ascii_alpha(c) || is_ascii_digit(c);
	}

	inline constexpr char to_lower(char c)
	{
		return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
	}

	// ── Trimming ──────────────────────────────────────────────────────────

	// A view of `sv` with surrounding whitespace removed.
	//
	// Returns a VIEW, so it never allocates and never copies. Handing it a
	// temporary would be a dangling read — `trim(w.toUTF8())` would return a
	// view into a std::string destroyed at the end of the full expression —
	// which is what the two overloads below exist to prevent. Between them,
	// every argument form is safe: a literal and an lvalue string yield a
	// view, and a temporary yields an owning copy.
	inline constexpr std::string_view trim(std::string_view sv)
	{
		while(!sv.empty() && is_ascii_space(sv.front()))
		{
			sv.remove_prefix(1);
		}
		while(!sv.empty() && is_ascii_space(sv.back()))
		{
			sv.remove_suffix(1);
		}
		return sv;
	}

	// A temporary std::string gets an OWNING result instead, because a view
	// into it would dangle at the end of the full expression. This is the
	// shape `trim(control->valueText().toUTF8())` takes at twenty call sites,
	// and it is why the answer is an overload rather than a deleted function:
	// deleting it made every string LITERAL ambiguous too (both `const
	// char[N]` -> string_view and -> std::string are user-defined conversions
	// of equal rank), which is a worse trade than the allocation.
	inline std::string trim(std::string&& owned)
	{
		return std::string{trim(std::string_view{owned})};
	}

	// A string literal has static storage, so the view is safe — and this
	// exact match is what keeps `trim("x")` from being ambiguous between the
	// two overloads above.
	inline constexpr std::string_view trim(const char* text)
	{
		return trim(std::string_view{text});
	}

	// Leading and trailing whitespace off a person-typed field, as an owned
	// string. A slug typed with a trailing space is not the slug the coach
	// believes they typed.
	inline std::string trim_copy(std::string_view sv)
	{
		return std::string{trim(sv)};
	}

	// Nothing but whitespace — which includes the genuinely empty string.
	// What decides whether a typed comment body, task title or type name
	// counts as absent.
	inline constexpr bool is_blank(std::string_view sv)
	{
		return trim(sv).empty();
	}

	// ── UTF-8 ─────────────────────────────────────────────────────────────

	// One decoded code point and how many bytes it took. Decoding is strict:
	// an overlong form, a surrogate, anything above U+10FFFF, a bad
	// continuation byte or a truncated sequence is `valid == false` over one
	// byte (code U+FFFD), so a caller walking a string by `length` always
	// moves forward and can skip or refuse the bad byte.
	//
	// One decoder for the badge letters (widgets/initials.hpp) and the
	// display name rules (auth/display_name_rules.cpp): two copies of "what
	// is valid UTF-8" would be two answers to whether a name can be read.
	struct utf8_unit
	{
		char32_t    code{0};
		std::size_t length{1};
		bool        valid{true};
	};

	// The unit starting at byte `at`, which must be less than text.size().
	inline constexpr utf8_unit decode_utf8(std::string_view text, std::size_t at)
	{
		constexpr utf8_unit invalid{0xFFFD, 1, false};
		const auto          lead = static_cast<unsigned char>(text[at]);
		if(lead < 0x80)
		{
			return {lead, 1, true};
		}
		std::size_t length   = 0;
		char32_t    code     = 0;
		char32_t    smallest = 0;
		if((lead >> 5) == 0x6)
		{
			length   = 2;
			code     = lead & 0x1FU;
			smallest = 0x80;
		}
		else if((lead >> 4) == 0xE)
		{
			length   = 3;
			code     = lead & 0x0FU;
			smallest = 0x800;
		}
		else if((lead >> 3) == 0x1E)
		{
			length   = 4;
			code     = lead & 0x07U;
			smallest = 0x10000;
		}
		else
		{
			return invalid;
		}
		if(at + length > text.size())
		{
			return invalid;
		}
		for(std::size_t i = 1; i < length; ++i)
		{
			const auto next = static_cast<unsigned char>(text[at + i]);
			if((next >> 6) != 0x2)
			{
				return invalid;
			}
			code = (code << 6) | (next & 0x3FU);
		}
		if(code < smallest || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF))
		{
			return invalid;
		}
		return {code, length, true};
	}

	// ── Case folding and comparison ───────────────────────────────────────

	inline std::string to_lower(std::string_view sv)
	{
		std::string out;
		out.reserve(sv.size());
		for(const char c: sv)
		{
			out.push_back(to_lower(c));
		}
		return out;
	}

	// ASCII case-insensitive equality, without allocating either side.
	//
	// Three hand-written loops did this before: task_db's same_name (are
	// these two task types the same entry?), mentions' matches_at (does this
	// roster name start here?) and site_url's starts_with_scheme (RFC 3986
	// says a scheme is case-insensitive).
	inline constexpr bool iequals(std::string_view a, std::string_view b)
	{
		if(a.size() != b.size())
		{
			return false;
		}
		for(std::size_t i = 0; i < a.size(); ++i)
		{
			if(to_lower(a[i]) != to_lower(b[i]))
			{
				return false;
			}
		}
		return true;
	}

	inline constexpr bool istarts_with(std::string_view sv, std::string_view prefix)
	{
		return sv.size() >= prefix.size() && iequals(sv.substr(0, prefix.size()), prefix);
	}

	// ── Joining ───────────────────────────────────────────────────────────

	// The separator goes BETWEEN elements and never after the last, which is
	// the whole content of the eight hand-written copies this replaces. They
	// were split between two spellings of the same idea (`joined.empty() ? ""
	// : " "` and `if(!out.empty()) out += ", "`), and both are easy to write
	// with an off-by-one that only shows on the last element.
	inline std::string join(std::span<const std::string> parts, std::string_view separator)
	{
		std::string out;
		for(const auto& part: parts)
		{
			if(!out.empty())
			{
				out += separator;
			}
			out += part;
		}
		return out;
	}

	// "A", "A and B", "A, B and C": a sentence's list, with no comma before the
	// "and". Empty for none. `join` is for a list; this is for prose, which is
	// why the last separator differs and the rule is written once.
	inline std::string join_and(std::span<const std::string> parts)
	{
		std::string out;
		for(std::size_t i = 0; i < parts.size(); ++i)
		{
			if(i > 0)
			{
				out += i + 1 == parts.size() ? " and " : ", ";
			}
			out += parts[i];
		}
		return out;
	}

	// Join a range through a projection, for the callers whose elements are
	// not strings yet — a list of user ids rendered as display names, say.
	// Deliberately a plain loop rather than views::transform: several callers
	// pass a projection that reaches a database, and a lazy view would defer
	// those lookups to an unclear point.
	template<class Range, class Project>
	std::string join_with(const Range& range, std::string_view separator, Project project)
	{
		std::string out;
		for(const auto& element: range)
		{
			if(!out.empty())
			{
				out += separator;
			}
			out += project(element);
		}
		return out;
	}

	// ── Slugs ─────────────────────────────────────────────────────────────

	// Lowercase, replace every run of non-alphanumeric characters with a
	// single hyphen, and trim hyphens from both ends.
	//
	// Used for page and robot slugs (paths::slugify forwards here) and for
	// stored media filenames (media::filename_for). Those two were separate
	// implementations under a comment in upload_guard.cpp claiming "the rule
	// here is narrower" — it was not narrower, it was the same rule written
	// twice, and the comment is what would have stopped anyone noticing when
	// one of them changed.
	//
	// The result can be empty (an input that is entirely punctuation), and
	// both callers have to decide what that means for them: a filename of
	// nothing but an extension is a hidden file, not a filename.
	inline std::string slugify(std::string_view sv)
	{
		std::string out;
		out.reserve(sv.size());
		bool pending_hyphen = false;
		for(const char c: sv)
		{
			if(is_ascii_alnum(c))
			{
				if(pending_hyphen && !out.empty())
				{
					out.push_back('-');
				}
				pending_hyphen = false;
				out.push_back(to_lower(c));
			}
			else
			{
				pending_hyphen = true;
			}
		}
		return out;
	}

	// ── Sizes ─────────────────────────────────────────────────────────────

	// "N bytes" (or "1 byte") under 1 KB, otherwise one decimal place of KB
	// or MB. Uploads and attachments are capped at 8 MB, so KB and MB cover
	// every real file; bytes stays reachable for small fixtures in tests.
	//
	// Three screens show a file's size (the attachment review, a task's
	// comment thread, the dashboard's unlisted files). The first two each
	// carried their own copy of this, under a comment saying a third should
	// grow whatever unit the other grew.
	inline std::string human_size(std::uintmax_t bytes)
	{
		if(bytes < 1024)
		{
			return std::to_string(bytes) + (bytes == 1 ? " byte" : " bytes");
		}
		const double kb = static_cast<double>(bytes) / 1024.0;
		char         buf[32];
		if(kb < 1024.0)
		{
			std::snprintf(buf, sizeof(buf), "%.1f KB", kb);
			return buf;
		}
		std::snprintf(buf, sizeof(buf), "%.1f MB", kb / 1024.0);
		return buf;
	}

	// ── Files ─────────────────────────────────────────────────────────────

	// The whole file, or nullopt if it could not be opened.
	//
	// Six copies of the ifstream/stringstream/rdbuf dance preceded this, and
	// five of them could not tell a missing file from an empty one — they
	// took the default-constructed "" and carried on, so seed_loader and
	// manifest_writer both reported "this JSON is malformed" for a file that
	// was never there. Returning optional makes each caller say which it
	// meant; the ones that genuinely do not care spell that value_or("").
	//
	// Binary mode always: the callers that read image and attachment bytes
	// need it, and it changes nothing for the ones reading JSON.
	inline std::optional<std::string> read_file(const std::filesystem::path& path)
	{
		std::ifstream in{path, std::ios::binary};
		if(!in)
		{
			return std::nullopt;
		}
		std::ostringstream buffer;
		buffer << in.rdbuf();
		return std::move(buffer).str();
	}
} // namespace text
