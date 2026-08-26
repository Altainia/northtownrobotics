#pragma once

#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// NORTHTOWN_SITE_URL: what the site believes its own origin is.
//
// Every absolute link this site builds is this value plus an absolute path —
// "/claim/<token>" on a claim link and inside its QR code, "/verify/<token>"
// in an address-confirmation mail, "/tasks/<id>" and "/members" in a task
// digest, "/admin/inbox" in a contact digest. Nothing else about the site is
// affected: browsing, signing in, the board and every in-app link are
// path-relative and work whatever this says.
//
// It lives in its own header, rather than inline in main.cpp beside the
// std::getenv that feeds it, for one reason: **no test target compiles or
// links main.cpp**, so anything decided there is unobservable without
// standing up a server. That is exactly how the shape of this value went
// unchecked while its length and its blankness were both reasoned about. The
// rules below are a pure function of the raw environment string, and
// tests/test_site_url.cpp is the whole of their coverage.
namespace site_url
{
	// The origin the public site is deployed at, used when the variable is
	// unset or blank. A default rather than a required setting because the
	// overwhelmingly common deployment is the real one.
	inline constexpr std::string_view default_value = "https://northtownrobotics.com";

	struct resolution
	{
		// What the site should use. The configured value verbatim whenever
		// one was given, malformed or not — see the no-repair note below.
		std::string value;

		// One line for stderr, or nothing. Every problem found in the value,
		// joined, so an operator restarting the server fixes the whole thing
		// once instead of discovering the next typo on the next restart.
		std::optional<std::string> warning;
	};

	namespace detail
	{
		inline bool is_space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

		inline bool blank(std::string_view sv)
		{
			for(const char c: sv)
			{
				if(!is_space(c))
				{
					return false;
				}
			}
			return true;
		}

		// A view of sv with surrounding whitespace removed. Every shape check
		// below reads THIS, never the raw value: whitespace is one problem to
		// report, not a reason for the next five checks to answer a different
		// question. Both directions of that were real — a leading space made
		// " https://x.org" report a missing scheme, which is false and sends
		// an operator after the wrong mistake; a trailing space made
		// "https://x.org/ " report only the whitespace and HIDE the trailing
		// slash, which is the fix-one-thing-restart-meet-the-next outcome the
		// joined warning exists to prevent. The raw value is still what the
		// site uses and what the warning quotes back — see the no-repair note.
		inline std::string_view trimmed(std::string_view sv)
		{
			while(!sv.empty() && is_space(sv.front()))
			{
				sv.remove_prefix(1);
			}
			while(!sv.empty() && is_space(sv.back()))
			{
				sv.remove_suffix(1);
			}
			return sv;
		}

		// Schemes are case-insensitive per RFC 3986 and every browser follows
		// them, so "HTTPS://" is odd rather than broken and must not be
		// reported as a typo.
		inline bool starts_with_scheme(std::string_view sv, std::string_view scheme)
		{
			if(sv.size() < scheme.size())
			{
				return false;
			}
			for(std::size_t i = 0; i < scheme.size(); ++i)
			{
				if(std::tolower(static_cast<unsigned char>(sv[i])) != scheme[i])
				{
					return false;
				}
			}
			return true;
		}
	} // namespace detail

	// `configured` is the raw std::getenv result: nullptr when unset.
	//
	// WARN AND CONTINUE, and do not repair. Three decisions in one, each
	// deliberate:
	//
	//   Warn rather than refuse to start. A malformed origin breaks the
	//   site's absolute links and nothing else, and the warning arrives at
	//   the moment it is cheapest to act on — an operator's own terminal, on
	//   the deploy that introduced it. Refusing to start would convert a
	//   site whose public pages, sign-in and task board all still work into
	//   a total outage, on a volunteer-run deployment that may be restarting
	//   unattended. It would also make this heuristic authoritative, and it
	//   is only a heuristic: a path prefix is accepted precisely because a
	//   reverse proxy may strip one, so a false positive here must never be
	//   able to take the site down.
	//
	//   Continue with the CONFIGURED value, never the default. A staging
	//   host whose origin is a typo would otherwise start minting links into
	//   production — links that resolve, sent to the wrong site, which is
	//   far harder to notice than links that plainly fail.
	//
	//   Repair nothing, not even a trailing slash. Trimming one would fix
	//   the commonest typo and would also mean the site's links no longer
	//   equal NORTHTOWN_SITE_URL, which is the assumption main.cpp's
	//   read-once comment and the QR capacity arithmetic (strlen + 71 bytes
	//   against version 10's 213) both rest on. One rule — the value you set
	//   is the value used — is checkable by reading; a value that is
	//   sometimes silently rewritten is not, and a repaired deployment never
	//   gets its configuration fixed.
	inline resolution resolve(const char* configured)
	{
		// Blank counts as unset, the same rule mail::prefer_environment
		// applies to the mail settings. `export NORTHTOWN_SITE_URL=` would
		// otherwise leave every absolute link a bare path.
		if(configured == nullptr || detail::blank(configured))
		{
			return resolution{std::string{default_value}, std::nullopt};
		}

		const std::string        value{configured};
		std::vector<std::string> problems;

		// The raw value is what the site uses and what the warning quotes
		// back; `shape` is what every check below reads. See detail::trimmed.
		const std::string_view shape = detail::trimmed(value);

		if(shape.size() != value.size())
		{
			// A `.env` line written `NORTHTOWN_SITE_URL = https://x.org`, or
			// a trailing space nobody can see.
			problems.emplace_back("has leading or trailing whitespace");
		}

		const bool has_scheme =
		  detail::starts_with_scheme(shape, "https://") || detail::starts_with_scheme(shape, "http://");
		bool host_missing = false;
		if(!has_scheme)
		{
			problems.emplace_back("does not begin with http:// or https://");
		}
		else
		{
			// Everything from after the "//" up to the first delimiter is the
			// authority — host, optionally ":port".
			const auto authority_start = shape.find("//") + 2;
			auto       authority_end   = shape.find_first_of("/?#", authority_start);
			if(authority_end == std::string_view::npos)
			{
				authority_end = shape.size();
			}
			const auto authority = shape.substr(authority_start, authority_end - authority_start);

			// NOT merely "is the authority empty". That was the first version
			// of this check and it was too generous by exactly the cases it
			// most needed to catch: "https://:8443" and "https://north
			// town.org" both have a non-empty authority, and both resolved
			// with nothing to say at all — the feature shipping silent on the
			// failure it exists to report. What must be non-empty is the part
			// BEFORE the port, and a host never contains a space.
			//
			// An IPv6 literal survives this without a false warning, but by
			// luck rather than by handling: "[::1]:9000" splits at the FIRST
			// colon, so `host` becomes "[" — nonsense, non-empty, and
			// therefore quiet. That is the right outcome for a valid address
			// and the wrong mechanism, so it will not catch a malformed one
			// like "https://[]:9000". Deliberate: this is a heuristic whose
			// job is to name obvious typos loudly, not to validate a URL, and
			// a bracket-aware split would be more code arguing about a case
			// no volunteer-run deployment has ever typed.
			const auto port_at = authority.find(':');
			const auto host    = port_at == std::string_view::npos ? authority : authority.substr(0, port_at);

			host_missing = host.empty();
			if(host_missing)
			{
				problems.emplace_back("names no host");
			}
			else if(authority.find_first_of(" \t\n\r\f\v") != std::string_view::npos)
			{
				// Interior whitespace, which the trim above cannot reach: a
				// wrapped or mangled config line, never a hostname.
				problems.emplace_back("has whitespace inside its host");
			}
		}

		if(shape.find('?') != std::string_view::npos || shape.find('#') != std::string_view::npos)
		{
			// An absolute path appended after either produces a link that is
			// not merely wrong but unrecognisable.
			problems.emplace_back("contains a query string or fragment");
		}

		// Skipped when the host is missing: the only slash in "https://" is
		// the scheme's own delimiter, and calling that a trailing slash sends
		// an operator looking for the wrong mistake.
		if(shape.back() == '/' && !host_missing)
		{
			// The likeliest typo, and it genuinely breaks: the site appends
			// absolute paths, so one trailing slash yields
			// "https://x.org//claim/<token>", whose first path segment is
			// empty — the claim dispatch never matches and the visitor gets
			// the site's ordinary 404.
			problems.emplace_back("ends in a trailing slash");
		}

		if(problems.empty())
		{
			return resolution{value, std::nullopt};
		}

		// The variable is named and the value quoted back so the line is
		// actionable without knowing what set it.
		std::string warning = "site: NORTHTOWN_SITE_URL is set to \"" + value + "\", which ";
		for(std::size_t i = 0; i < problems.size(); ++i)
		{
			warning += (i == 0 ? "" : (i + 1 == problems.size() ? " and " : ", ")) + problems[i];
		}
		warning +=
		  ". Every absolute link the site builds — claim links and their QR codes, address"
		  " verification, password resets, digest links — will be wrong; nothing else is affected."
		  " Starting anyway, with the value as configured.";

		return resolution{value, std::move(warning)};
	}
} // namespace site_url
