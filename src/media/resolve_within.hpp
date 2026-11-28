#pragma once

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace media
{
	// The canonical file `relative` (relative to media_dir, forward slashes)
	// names, when it lies STRICTLY inside media_dir/<subdir> after every
	// symlink and ".." is resolved — or nullopt. The directory itself is not
	// inside it, and a sibling sharing its prefix ("img-private" for "img")
	// is not either. Existence is not checked: a caller asks that itself.
	//
	// The one containment rule for anything that serves, rewrites or deletes
	// a file a manifest entry does NOT name (unlisted_resource, and the
	// dashboard's delete and adopt): for a named file, store_file's lexical
	// rule is enough because validate_manifest already holds. Never throws.
	//
	// Its own file, so a resource that only serves (media_resource,
	// attachment_resource) links it without the manifest writer behind
	// media_store.cpp.
	std::optional<std::filesystem::path> resolve_within(const std::filesystem::path& media_dir,
	                                                    std::string_view             subdir,
	                                                    const std::string&           relative);
}
