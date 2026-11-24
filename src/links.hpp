#pragma once

#include <optional>
#include <string_view>

#include "text.hpp"

// What counts as an external link: the one rule, in one place.
//
// Every link the site renders — Markdown copy, sponsor cards — decides
// whether it opens in a new tab and says so by asking this function, so the
// rule cannot drift between callers the way the copies text.hpp replaced did.
// The rendering half lives in widgets/external_links.hpp; this header is the
// decision alone, with no Wt and nothing but text.hpp, so it is testable
// without an application and includable from anywhere.
namespace links
{
	namespace detail
	{
		// The host of an http(s) or protocol-relative URL, or nothing when
		// `url` is neither or names no usable host. Everything after the
		// scheme's "//" up to the first '/', '?', '#' or ':' — so a port is
		// dropped, which is what lets "http://localhost:9000/x" match a site
		// at "http://localhost:9000".
		//
		// A heuristic, not a URL parser, for site_url.hpp's reason: its job
		// is to sort the links an editor actually writes. A host containing
		// whitespace is malformed and yields nothing; an IPv6 literal splits
		// at its first colon and yields "[", which matches no site host and
		// so reads as external — the safe direction for a real address.
		inline constexpr std::optional<std::string_view> host_of(std::string_view url)
		{
			std::string_view rest;
			if(text::istarts_with(url, "https://"))
			{
				rest = url.substr(8);
			}
			else if(text::istarts_with(url, "http://"))
			{
				rest = url.substr(7);
			}
			else if(url.starts_with("//"))
			{
				rest = url.substr(2);
			}
			else
			{
				return std::nullopt;
			}

			const auto end  = rest.find_first_of("/?#:");
			const auto host = end == std::string_view::npos ? rest : rest.substr(0, end);
			if(host.empty())
			{
				return std::nullopt;
			}
			for(const char c: host)
			{
				if(text::is_ascii_space(c))
				{
					return std::nullopt;
				}
			}
			return host;
		}
	} // namespace detail

	// True when `url` is http://, https:// (any case) or protocol-relative
	// AND its host is not `site_url`'s host (compared case-insensitively).
	//
	// Not external: mailto:, tel:, a #fragment, a relative path, any other
	// scheme, the site's own host written as an absolute URL, and anything
	// malformed ("https://", "not a url"). `site_url` is the already-resolved
	// NORTHTOWN_SITE_URL (site_url::resolve); when it names no host, every
	// well-formed http(s) link is external.
	inline constexpr bool is_external(std::string_view url, std::string_view site_url)
	{
		const auto host = detail::host_of(url);
		if(!host)
		{
			return false;
		}
		const auto own = detail::host_of(text::trim(site_url));
		return !own || !text::iequals(*host, *own);
	}
} // namespace links
