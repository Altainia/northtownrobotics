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

	// The same preview for a robot, a sponsor and an event, keyed by row id
	// as their editors are (/admin/robots/<id>, ...): the item's draft, or
	// its live row with no draft (or a draft that cannot be read), drawn by
	// the public renderer through draft_images, inside the same note and
	// "Back to the editor" link. The live row's id (and a robot's slug, so
	// its gallery is the album it has now) stays; everything a visitor reads
	// is the draft's. An item that is Not on site previews all the same.
	//
	// * A robot: its robot page.
	// * A sponsor: the sponsors section, the sponsor drawn in its tier in
	//   place of its live row (or added there when it is Not on site).
	// * An event: the season schedule with the event in place of its live row,
	//   after an "Upcoming Events" list when the event is upcoming.
	//
	// Null for an id no row has, or a viewer holding neither draft_content
	// nor administer_site, exactly as make_page_preview.
	std::unique_ptr<Wt::WWidget> make_robot_preview(long long id, const render_context& ctx);
	std::unique_ptr<Wt::WWidget> make_sponsor_preview(long long id, const render_context& ctx);
	std::unique_ptr<Wt::WWidget> make_event_preview(long long id, const render_context& ctx);
} // namespace admin
