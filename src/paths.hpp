#pragma once

#include <cctype>
#include <string>
#include <string_view>

namespace paths
{
	// ── Fixed paths ───────────────────────────────────────────────────────────
	inline constexpr std::string_view home_path     = "/";
	inline constexpr std::string_view contact_path  = "/contact";
	inline constexpr std::string_view schedule_path = "/schedule";
	inline constexpr std::string_view alumni_path   = "/alumni";
	inline constexpr std::string_view members_path  = "/members";

	// ── Prefixes (include trailing slash) ─────────────────────────────────────
	inline constexpr std::string_view robot_prefix = "/robots/";
	inline constexpr std::string_view claim_prefix = "/claim/";
	// Must never be "/media/": that is one of the 19 real, indexed URLs from
	// the live site being recreated here (the "Media" gallery page), and
	// Wt's httpd claims whatever path prefix a resource is mounted at before
	// a request ever reaches the application — so a resource mounted at
	// "/media/" makes a page at that same path permanently unreachable,
	// silently, with no redirect. That is worse than the retired-URL 404s
	// this project 301s away from. "/asset/" is not a page slug anywhere in
	// content/pages.json and is reserved as such in seed_loader.cpp.
	inline constexpr std::string_view media_prefix = "/asset/";

	// Consume the next slash-delimited segment from sv. Strips a leading '/'
	// first if present. Updates sv to the remainder (no leading slash).
	// Returns the consumed segment, empty if sv was empty.
	inline std::string_view take_segment(std::string_view& sv)
	{
		if(!sv.empty() && sv.front() == '/')
		{
			sv.remove_prefix(1);
		}
		const auto pos = sv.find('/');
		if(pos == std::string_view::npos)
		{
			const auto seg = sv;
			sv             = {};
			return seg;
		}
		const auto seg = sv.substr(0, pos);
		sv.remove_prefix(pos + 1);
		return seg;
	}

	// Lowercase, replace every run of non-alphanumeric characters with a single
	// hyphen, and trim hyphens from both ends. Used to derive page and robot
	// slugs from display names during content extraction.
	inline std::string slugify(std::string_view text)
	{
		std::string out;
		out.reserve(text.size());
		bool pending_hyphen = false;
		for(const unsigned char c: text)
		{
			if(std::isalnum(c) != 0)
			{
				if(pending_hyphen && !out.empty())
				{
					out.push_back('-');
				}
				pending_hyphen = false;
				out.push_back(static_cast<char>(std::tolower(c)));
			}
			else
			{
				pending_hyphen = true;
			}
		}
		return out;
	}
} // namespace paths
