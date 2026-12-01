#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/pages/<slug>/preview (drafts spec §3, Preview): the page's draft
	// drawn by the public renderers, through the draft's image overlay
	// (draft_images: its tray photos, the alt text written for each placement,
	// its album changes), under a note saying "Preview of a draft — not on the
	// site" and a link back to the editor. With no draft, the live page under
	// "There is no draft; this is the live page". An unpublished page previews
	// all the same: whoever opens it may open its editor.
	//
	// Null, which routing turns into the site's 404, for a slug no page has or
	// a viewer holding neither draft_content nor administer_site: a tray photo
	// is served only to those, and the preview is for whoever edits the page.
	std::unique_ptr<Wt::WWidget> make_page_preview(const std::string& slug, const render_context& ctx);
} // namespace admin
