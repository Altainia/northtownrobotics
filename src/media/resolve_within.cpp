#include "resolve_within.hpp"

#include <system_error>

namespace media
{
	std::optional<std::filesystem::path> resolve_within(const std::filesystem::path& media_dir,
	                                                    std::string_view             subdir,
	                                                    const std::string&           relative)
	{
		std::error_code ec;
		const auto      canonical_root = std::filesystem::weakly_canonical(media_dir, ec);
		if(ec)
		{
			return std::nullopt;
		}
		const auto served_root = std::filesystem::weakly_canonical(canonical_root / subdir, ec);
		if(ec)
		{
			return std::nullopt;
		}
		auto candidate = std::filesystem::weakly_canonical(canonical_root / relative, ec);
		if(ec)
		{
			return std::nullopt;
		}

		// Strictly inside, with a separator boundary.
		const auto root_str      = served_root.string();
		const auto candidate_str = candidate.string();
		const bool inside = candidate_str.size() > root_str.size() &&
		                    candidate_str.compare(0, root_str.size(), root_str) == 0 &&
		                    candidate_str[root_str.size()] == std::filesystem::path::preferred_separator;
		if(!inside)
		{
			return std::nullopt;
		}
		return candidate;
	}
}
