#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/photos: the shared photo tray (drafts spec section 4). Anyone who
	// may upload photos uploads here without a draft and sees every photo in
	// the tray; Delete is offered on one's own photo (a coach or administrator:
	// anyone's) unless a draft places it.
	std::unique_ptr<Wt::WWidget> make_photo_tray_view(const render_context& ctx);
} // namespace admin
