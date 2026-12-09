#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/pages/<slug>/preview (working-copy spec): what the editor's
	// Preview shows. The viewer's OWN working copy of the page
	// (draft_db::find_unsaved with the session's account, never anyone
	// else's) under "Preview of your changes — not on the site"; with none,
	// the shared draft under "Preview of a draft — not on the site"; with
	// neither, the live page under "There is no draft; this is the live
	// page". Each is drawn by the public renderers through the draft overlay
	// (draft_images: tray photos, the words written for each placement,
	// album changes), and for a drafter through withholding_images. A copy
	// that cannot be read previews what is saved and says so. The note
	// links back to the editor. An unpublished page previews all the same.
	//
	// Null, which routing turns into the site's 404, for a slug no page has or
	// a viewer holding neither draft_content nor administer_site: a tray photo
	// is served only to those, and the preview is for whoever edits the page.
	std::unique_ptr<Wt::WWidget> make_page_preview(const std::string& slug, const render_context& ctx);

	// /admin/pages/<slug>/preview/draft: always the shared draft, whatever
	// the viewer's copy holds (the drafts list and the editor's draft banner
	// link here, to review what was submitted); a draft that cannot be read
	// previews the live page and says so. Null, the 404, with no draft, and
	// for whatever make_page_preview answers null.
	std::unique_ptr<Wt::WWidget> make_page_draft_preview(const std::string& slug, const render_context& ctx);

	// The same two previews for a robot, a sponsor and an event, keyed by row
	// id as their editors are (/admin/robots/<id>/preview and
	// /admin/robots/<id>/preview/draft, ...). The live row's id (and a
	// robot's slug, so its gallery is the album it has now, moved to the
	// drawn slug) stays; everything a visitor reads is the copy's or the
	// draft's. An item that is Not on site previews all the same.
	//
	// * A robot: its robot page.
	// * A sponsor: the sponsors section, the sponsor drawn in its tier in
	//   place of its live row (or added there when it is Not on site).
	// * An event: the season schedule with the event in place of its live row,
	//   after an "Upcoming Events" list when the event is upcoming.
	//
	// Null for an id no row has, or a viewer holding neither draft_content
	// nor administer_site, exactly as the page's; the draft previews also
	// with no draft.
	std::unique_ptr<Wt::WWidget> make_robot_preview(long long id, const render_context& ctx);
	std::unique_ptr<Wt::WWidget> make_sponsor_preview(long long id, const render_context& ctx);
	std::unique_ptr<Wt::WWidget> make_event_preview(long long id, const render_context& ctx);
	std::unique_ptr<Wt::WWidget> make_robot_draft_preview(long long id, const render_context& ctx);
	std::unique_ptr<Wt::WWidget> make_sponsor_draft_preview(long long id, const render_context& ctx);
	std::unique_ptr<Wt::WWidget> make_event_draft_preview(long long id, const render_context& ctx);
} // namespace admin
