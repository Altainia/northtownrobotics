#pragma once

#include <string>

#include "widgets/render_context.hpp"

// A robot's Gallery is the media album named by its slug (robot_page.cpp,
// media_db::load_album(robot.slug)), so a slug change must take the album
// with it. The robot lives in content_db and the album in the manifest:
// two stores, two writes. These two calls bracket the robot's own write.
namespace admin
{
	// Asked BEFORE the robot is written: why its gallery cannot move from
	// album `from` to album `to`, or "" when it can (or there is nothing to
	// move). Refused when `to` already holds photos, because moving into it
	// would merge two galleries with nothing to tell them apart afterwards,
	// and when the image list cannot be read.
	std::string robot_album_move_refusal(const render_context& ctx, const std::string& from, const std::string& to);

	// Done AFTER the robot is written: every photo in album `from` now in
	// album `to`, saved to the manifest under its write hold. "" on success or
	// when there was nothing to move; otherwise a sentence saying the photos
	// stayed under `from`, for the caller to report beside its own success.
	std::string move_robot_album(const render_context& ctx, const std::string& from, const std::string& to);
} // namespace admin
