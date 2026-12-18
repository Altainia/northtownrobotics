#pragma once

#include <algorithm>
#include <optional>
#include <string>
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
		// '/' or '\\': browsers treat a backslash as a slash in http(s) URLs.
		inline constexpr bool is_slash(char c)
		{
			return c == '/' || c == '\\';
		}

		// The host a browser would navigate to for an http(s) or
		// protocol-relative URL, or nothing when `url` is neither or names no
		// usable host.
		//
		// Read the way a browser reads it, because the cases where a naive
		// read differs are exactly the ones that make an off-site link look
		// like ours:
		//
		//   * Scheme "http:" or "https:" in any case, then a run of TWO OR
		//     MORE slashes — "https:///evil.org" and "////evil.org" are
		//     repaired by browsers and go to evil.org, so they are read the
		//     same. Without a scheme, two or more leading slashes are a
		//     protocol-relative URL. One slash, or none, is a path.
		//   * The authority runs to the first '/', '\\', '?' or '#'.
		//   * Userinfo is dropped: the host follows the LAST '@'. Cutting at
		//     the first ':' instead read "https://northtownrobotics.com:pw@evil.org/"
		//     as our own host when a browser goes to evil.org.
		//   * Then the port is dropped at the first ':', which is what lets
		//     "http://localhost:9000/x" match a site at "http://localhost:9000".
		//
		// Still a heuristic, not a URL parser, for site_url.hpp's reason. An
		// empty host ("https://", "https://:8443/", "//") or one containing
		// whitespace is malformed and yields nothing. An IPv6 literal splits
		// at its first colon and yields "[", which matches no site host and so
		// reads as external — the safe direction for a real address.
		//   * A tab, CR or LF anywhere is removed first, as a browser does:
		//     "ht\ttps://evil.org" goes to evil.org.
		//   * A scheme other than the page's own (`page_scheme`, "http" or
		//     "https") goes straight to the authority, with any number of
		//     slashes or none (WHATWG's special-authority-ignore-slashes), so
		//     "http:evil.org" on an https page goes to evil.org. Only the
		//     page's own scheme needs the two slashes; "https:evil.org" on an
		//     https page is a path. An unknown page scheme reads every scheme
		//     as another one: the safe direction, external.
		inline std::optional<std::string> host_of(std::string_view raw, std::string_view page_scheme)
		{
			std::string cleaned;
			cleaned.reserve(raw.size());
			for(const char c: raw)
			{
				if(c != '\t' && c != '\n' && c != '\r')
				{
					cleaned.push_back(c);
				}
			}
			const auto url = text::trim(std::string_view{cleaned});

			std::string_view rest = url;
			std::string_view scheme;
			if(text::istarts_with(url, "https:"))
			{
				scheme = "https";
				rest   = url.substr(6);
			}
			else if(text::istarts_with(url, "http:"))
			{
				scheme = "http";
				rest   = url.substr(5);
			}

			const bool slashes_optional = !scheme.empty() && !text::iequals(scheme, page_scheme);
			if(!slashes_optional && (rest.size() < 2 || !is_slash(rest[0]) || !is_slash(rest[1])))
			{
				return std::nullopt;
			}
			while(!rest.empty() && is_slash(rest.front()))
			{
				rest.remove_prefix(1);
			}

			const auto authority_end = rest.find_first_of("/\\?#");
			auto       host          = authority_end == std::string_view::npos ? rest : rest.substr(0, authority_end);

			if(const auto at = host.rfind('@'); at != std::string_view::npos)
			{
				host.remove_prefix(at + 1);
			}
			if(const auto port = host.find(':'); port != std::string_view::npos)
			{
				host = host.substr(0, port);
			}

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
			return std::string{host};
		}

		// "https" or "http" from the site's own address, or empty.
		inline std::string_view scheme_of(std::string_view site_url)
		{
			site_url = text::trim(site_url);
			if(text::istarts_with(site_url, "https:"))
			{
				return "https";
			}
			if(text::istarts_with(site_url, "http:"))
			{
				return "http";
			}
			return {};
		}
	} // namespace detail

	// True when `url` is http://, https:// (any case) or protocol-relative
	// AND its host is not `site_url`'s host (compared case-insensitively).
	//
	// Not external: mailto:, tel:, a #fragment, a relative path, any other
	// scheme, the site's own host written as an absolute URL, and anything
	// malformed ("https://", "not a url"). The host is the one a browser
	// would go to (see host_of): after any userinfo, and with extra slashes
	// repaired, so "https://northtownrobotics.com:pw@evil.org/" and
	// "https:///evil.org" are both external. `site_url` is the
	// already-resolved NORTHTOWN_SITE_URL (site_url::resolve); when it names
	// no host, every well-formed http(s) link is external.
	inline bool is_external(std::string_view url, std::string_view site_url)
	{
		const auto scheme = detail::scheme_of(site_url);
		const auto host   = detail::host_of(url, scheme);
		if(!host)
		{
			return false;
		}
		const auto own = detail::host_of(text::trim(site_url), scheme);
		return !own || !text::iequals(*host, *own);
	}
	// True when `url` is a page of this site a person may follow: not
	// external, not empty, not a bare #fragment, and either schemeless (a
	// path) or http/https (any case). mailto:, tel:, javascript: and any
	// other scheme are not pages. Used to open a link in a new tab from
	// inside a popup, where leaving in the same tab would lose the popup.
	inline bool is_own_page(std::string_view url, std::string_view site_url)
	{
		url = text::trim(url);
		if(url.empty() || url.front() == '#' || is_external(url, site_url))
		{
			return false;
		}
		if(text::istarts_with(url, "https:") || text::istarts_with(url, "http:"))
		{
			return true;
		}
		// A scheme is a colon before any '/', '?' or '#'.
		const auto colon = url.find(':');
		return colon == std::string_view::npos || colon > url.find_first_of("/?#");
	}

	// Whether `url` holds a byte a header or an address must never carry
	// as written: a space or a control character (0x00 to 0x20), or DEL. A
	// caller sending a browser somewhere by an address it was handed refuses
	// such an address rather than trusting what writes it out to escape it.
	inline bool has_control_or_space(std::string_view url)
	{
		for(const char c: url)
		{
			const auto byte = static_cast<unsigned char>(c);
			if(byte <= 0x20 || byte == 0x7F)
			{
				return true;
			}
		}
		return false;
	}

	// True when `url` is an address on the web a visitor's browser can open:
	// http:// or https:// (any case) with a host (host_of). Not javascript:,
	// data:, mailto: or any other scheme, not a path, not protocol-relative,
	// and not a bare "acme.com", which a browser resolves against this site.
	// What a field that holds another site's address must hold before it is
	// drawn as a link: an href passes through Wt as written, so a javascript:
	// one would run on this site's origin when clicked.
	inline bool is_web_address(std::string_view url)
	{
		url = text::trim(url);
		return (text::istarts_with(url, "https:") || text::istarts_with(url, "http:")) &&
		       detail::host_of(url, detail::scheme_of(url)).has_value();
	}

	// What a typed website field stores: "" for nothing typed (no website), a
	// web address as typed (trimmed), or a bare domain ("acme.com",
	// "www.acme.com/about") with "https://" put in front, which is how people
	// write an address. nullopt for anything else — another scheme, a path, a
	// word with no dot, whitespace, or a ':' or '@' in a schemeless address,
	// which would otherwise become a port or the userinfo of some other host.
	inline std::optional<std::string> website_from(std::string_view typed)
	{
		typed = text::trim(typed);
		if(typed.empty())
		{
			return std::string{};
		}
		if(is_web_address(typed))
		{
			return std::string{typed};
		}
		const auto host_end   = typed.find_first_of("/?#");
		const auto host       = typed.substr(0, host_end);
		const bool plain_host = !host.empty() && host.find('.') != std::string_view::npos && host.front() != '.' &&
		                        host.back() != '.' && typed.find_first_of(":@\\") == std::string_view::npos &&
		                        std::ranges::none_of(typed, [](char c) { return text::is_ascii_space(c); });
		if(!plain_host)
		{
			return std::nullopt;
		}
		auto completed = "https://" + std::string{typed};
		return is_web_address(completed) ? std::optional<std::string>{std::move(completed)} : std::nullopt;
	}

	// The host a browser goes to for an http(s) address, lower-cased (after any
	// userinfo, before any port), or "" when there is none: a path, another
	// scheme or nothing. For showing where a link leads.
	inline std::string host_for_display(std::string_view url)
	{
		url = text::trim(url);
		if(!is_web_address(url))
		{
			return {};
		}
		const auto host = detail::host_of(url, detail::scheme_of(url));
		return host ? text::to_lower(*host) : std::string{};
	}
} // namespace links
