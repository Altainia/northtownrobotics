#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <set>
#include <string>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/photos: the shared photo tray (drafts spec section 4). Anyone who
	// may upload photos uploads here without a draft and sees every photo in
	// the tray; Delete is offered on one's own photo (a coach or administrator:
	// anyone's) unless a draft places it.
	std::unique_ptr<Wt::WWidget> make_photo_tray_view(const render_context& ctx);

	// What a tray upload is given, wherever it is made (this screen, the
	// drafters' picker): the keys a new tray key must avoid (every key the
	// image list lists or still names, a place's or an entry's, every key
	// live content names, listed or not, and every draft's;
	// accept_tray_upload checks the tray itself), and today's date in the
	// team's zone, YYYY-MM-DD.
	std::set<std::string> tray_taken_keys(media::manifest_writer& manifest, draft_db& drafts, content_db& content);
	std::string           tray_upload_date();
} // namespace admin
