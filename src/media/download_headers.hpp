#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "text.hpp"

// What every response serving a member's file carries, and the one rule for
// a download's suggested name. Header-only, no Wt.
//
// /attachment/, /unlisted/ and /document/ each serve bytes a member put
// there (a task photo, a file nobody listed, a coach's upload kept byte for
// byte, an SVG among them uncleaned), so each sets these on EVERY response,
// refusals included, before any branch: the media CSP (no script, a sandboxed
// unique origin, so an SVG or HTML-looking file opened at its URL is inert),
// nosniff, and a Cache-Control that keeps the bytes out of a shared cache
// and out of a shop computer's disk cache for the next person at it.
namespace media
{
	inline std::vector<std::pair<std::string, std::string>> private_file_headers()
	{
		return {
		  {"Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox"},
		  {"X-Content-Type-Options", "nosniff"},
		  {"Cache-Control", "no-store, private"},
		};
	}

	// The longest fallback name kept: a generous cap on a header's length,
	// not a security boundary.
	inline constexpr std::size_t max_fallback_name_bytes = 200;

	// The quoted-string `filename="..."` of a Content-Disposition, from a name
	// someone else chose. A literal '"' or '\' would end or escape the quoted
	// string, so each becomes '_'; every control character (CR and LF most
	// importantly, which would start a second header line) is dropped rather
	// than replaced, so nothing here is structurally significant; each
	// non-ASCII character (one '_' per code point, and per byte of anything
	// that is not valid UTF-8) becomes '_', since the real name travels in
	// filename* (rfc5987_encode). Cut to max_fallback_name_bytes. May come
	// back empty: the caller names a default.
	inline std::string disposition_fallback_name(std::string_view raw)
	{
		std::string out;
		out.reserve(raw.size());
		for(std::size_t at = 0; at < raw.size();)
		{
			const auto unit = text::decode_utf8(raw, at);
			at += unit.length;
			if(unit.valid && (unit.code < 0x20 || unit.code == 0x7F))
			{
				continue;
			}
			if(!unit.valid || unit.code > 0x7E)
			{
				out.push_back('_');
				continue;
			}
			const auto c = static_cast<char>(unit.code);
			out.push_back(c == '"' || c == '\\' ? '_' : c);
		}
		if(out.size() > max_fallback_name_bytes)
		{
			out.resize(max_fallback_name_bytes);
		}
		return out;
	}

	// RFC 5987's value-chars for `filename*=UTF-8''...`: attr-char kept,
	// every other byte "%XX" in upper-case hex. Nothing it emits can end the
	// parameter or the header line.
	inline std::string rfc5987_encode(std::string_view raw)
	{
		constexpr std::string_view hex = "0123456789ABCDEF";
		std::string                out;
		out.reserve(raw.size() * 3);
		for(const unsigned char c: raw)
		{
			const bool alpha_digit = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
			if(alpha_digit || std::string_view{"!#$&+-.^_`|~"}.find(static_cast<char>(c)) != std::string_view::npos)
			{
				out.push_back(static_cast<char>(c));
				continue;
			}
			out.push_back('%');
			out.push_back(hex[c >> 4]);
			out.push_back(hex[c & 0x0F]);
		}
		return out;
	}
} // namespace media
