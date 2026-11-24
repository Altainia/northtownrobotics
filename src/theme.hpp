#pragma once

#include <optional>
#include <string>
#include <string_view>

#include "text.hpp"

// The visitor's colour-scheme choice, and the one guard that keeps the
// no-JavaScript switch from being an open redirect. Pure: no Wt, no project
// headers beyond text.hpp, so it is unit-testable without an application.
namespace theme
{
	enum class choice
	{
		dark,
		auto_,
		light
	};

	inline constexpr std::string_view cookie_name = "northtown_theme";

	// Exact, lowercase. "DARK", "dark ", "" and "dark;x" are all nullopt: a
	// cookie is attacker-controlled text and is never trimmed or case-folded
	// into something valid.
	inline std::optional<choice> parse_choice(std::string_view raw)
	{
		if(raw == "dark")
		{
			return choice::dark;
		}
		if(raw == "auto")
		{
			return choice::auto_;
		}
		if(raw == "light")
		{
			return choice::light;
		}
		return std::nullopt;
	}

	// Null (no cookie) or unparseable is Auto.
	inline choice from_cookie(const std::string* raw)
	{
		if(raw == nullptr)
		{
			return choice::auto_;
		}
		return parse_choice(*raw).value_or(choice::auto_);
	}

	// The <html data-theme> value; empty means "write no attribute".
	inline std::string_view attribute_value(choice c)
	{
		switch(c)
		{
			case choice::dark: return "dark";
			case choice::light: return "light";
			case choice::auto_: break;
		}
		return "";
	}

	// The word the URL and the cookie use for each choice.
	inline std::string_view choice_name(choice c)
	{
		switch(c)
		{
			case choice::dark: return "dark";
			case choice::light: return "light";
			case choice::auto_: break;
		}
		return "auto";
	}

	// /theme/<choice>?return=<return_path>, with return_path percent-encoded
	// the way encodeURIComponent does it: everything but A-Z a-z 0-9 and
	// -_.!~*'() becomes %XX (uppercase), so a '/', '?', '&' or '=' in the path
	// is never read as part of THIS query string, and a space is %20, never
	// '+' -- Wt decodes `return` once before safe_return sees it, and a '+'
	// left literal would arrive as a '+' rather than the space it stood for.
	inline std::string switch_href(choice c, std::string_view return_path)
	{
		constexpr std::string_view hex = "0123456789ABCDEF";
		constexpr std::string_view unreserved_marks = "-_.!~*'()";

		std::string out{"/theme/"};
		out += choice_name(c);
		out += "?return=";
		for(const char ch: return_path)
		{
			const auto u = static_cast<unsigned char>(ch);
			if(text::is_ascii_alnum(ch) || unreserved_marks.find(ch) != std::string_view::npos)
			{
				out.push_back(ch);
				continue;
			}
			out.push_back('%');
			out.push_back(hex[u >> 4]);
			out.push_back(hex[u & 0x0f]);
		}
		return out;
	}

	namespace detail
	{
		inline constexpr int hex_value(char c)
		{
			if(text::is_ascii_digit(c))
			{
				return c - '0';
			}
			const char lower = text::to_lower(c);
			if(lower >= 'a' && lower <= 'f')
			{
				return lower - 'a' + 10;
			}
			return -1;
		}

		// Percent-decode exactly once. nullopt on a malformed escape.
		inline std::optional<std::string> percent_decode(std::string_view in)
		{
			std::string out;
			out.reserve(in.size());
			for(std::size_t i = 0; i < in.size(); ++i)
			{
				if(in[i] != '%')
				{
					out.push_back(in[i]);
					continue;
				}
				if(i + 2 >= in.size())
				{
					return std::nullopt;
				}
				const int hi = hex_value(in[i + 1]);
				const int lo = hex_value(in[i + 2]);
				if(hi < 0 || lo < 0)
				{
					return std::nullopt;
				}
				out.push_back(static_cast<char>(hi * 16 + lo));
				i += 2;
			}
			return out;
		}

		inline bool has_control_or_space(std::string_view s)
		{
			for(const char c: s)
			{
				const auto u = static_cast<unsigned char>(c);
				if(u <= 0x20 || u == 0x7f)
				{
					return true;
				}
			}
			return false;
		}

		// Starts with exactly one '/', no backslash, no "://".
		inline bool is_local_path(std::string_view s)
		{
			if(s.empty() || s.front() != '/')
			{
				return false;
			}
			if(s.size() > 1 && s[1] == '/')
			{
				return false;
			}
			if(s.find('\\') != std::string_view::npos || s.find("://") != std::string_view::npos)
			{
				return false;
			}
			return !has_control_or_space(s);
		}
	} // namespace detail

	// Where /theme/<choice> sends the visitor afterwards. The value is judged
	// after one percent-decode (so /%5Cevil.org and /%2F%2Fevil.org are
	// caught) AND as written (so a header-splitting or whitespace-bearing
	// value never reaches the Location header); the text returned is the one
	// as written, query string included. Anything that is not a path on this
	// site is "/".
	inline std::string safe_return(std::string_view raw)
	{
		const auto decoded = detail::percent_decode(raw);
		if(!decoded.has_value() || !detail::is_local_path(raw) || !detail::is_local_path(*decoded))
		{
			return "/";
		}
		return std::string{raw};
	}
} // namespace theme
