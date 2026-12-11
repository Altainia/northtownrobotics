#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "admin/admin_routes.hpp"
#include "content/robot.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// The robots screen: every robot, newest year first, with a link into its
	// editor.
	std::unique_ptr<Wt::WWidget> make_robot_list(const render_context& ctx);

	// One robot's fields. Null when no robot has that id, which routing turns
	// into the site's 404 rather than an empty frame that looks like a working
	// screen.
	//
	// Keyed on the row id rather than on the slug, unlike make_page_editor. A
	// robot's slug is the one field an editor exists to fix — a robot seeded
	// with a slug that collides or that no URL can carry is exactly the row
	// someone opens this screen for — and a slug-keyed editor path cannot open
	// the row whose slug is the problem.
	std::unique_ptr<Wt::WWidget> make_robot_editor(long long id, const render_context& ctx);
	// A gallery photo's own page (no JavaScript): nullptr when the robot's
	// gallery has no such photo.
	std::unique_ptr<Wt::WWidget> make_robot_editor(long long id, const render_context& ctx,
	                                               std::optional<album_photo_ref> photo);

	// The revision summary: which fields a save actually changed. The sibling
	// of describe_page_change, and never empty for the same reason — a save
	// that moved nothing is itself the answer to "I edited this, why does it
	// still look wrong".
	// `also`: what changed besides the fields (a publish's "gallery"),
	// named after them.
	std::string describe_robot_change(const robot_entry& before, const robot_entry& after,
	                                  const std::vector<std::string>& also = {});
} // namespace admin
