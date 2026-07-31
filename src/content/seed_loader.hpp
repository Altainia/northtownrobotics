#pragma once

#include <filesystem>
#include <string>
#include <vector>

#include "content_db.hpp"

namespace content
{
	struct seed_result
	{
		int                      pages{0};
		int                      sections{0};
		int                      robots{0};
		int                      sponsors{0};
		int                      events{0};
		std::vector<std::string> errors;
	};

	// Load content/*.json into an empty database. A database that already has
	// pages is left untouched, so restarting the server never duplicates
	// content and never overwrites edits the sub-project 3 CMS will make.
	//
	// pages.json is required; robots.json, sponsors.json, and events.json are
	// optional. A malformed file is reported and skipped rather than thrown.
	seed_result seed_from_directory(content_db& db, const std::filesystem::path& dir);
} // namespace content
