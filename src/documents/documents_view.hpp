#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

#include "documents/document_db.hpp"

struct render_context; // widgets/render_context.hpp

namespace documents
{
	// /documents (spec 2026-12-07-team-documents-design.md, "Who sees what"
	// and "The member area"): one h1, "Documents" (#documents-heading); an h2
	// per heading holding anything the viewer may open (documents::may_open),
	// in the headings' order, and a list of those documents in theirs. Each is
	// its title (a file's a page link to /document/<id>, a download, never a
	// new tab; a link's its address, through ui::mark_external, so a new tab
	// when it leads off the site, or plain text when the address is not in
	// its stored form, is_stored_address), its description when it has one,
	// meta_line ("<type label>, <size>", or a link's host), and, for an
	// administer_site holder whose own role is not in the document's set,
	// its "Visible to: …" line.
	// With nothing to open, #documents-empty says so.
	//
	// Read once, at construction: a role or a set changed since shows at the
	// next load, and the download itself re-checks on every request.
	//
	// documents_reads (document_db.hpp) as the page needs them.
	documents_reads read_documents(document_db& db, long long user_id);

	class documents_view: public Wt::WContainerWidget
	{
	public:
		// Reads everything itself, and after recording the visit asks
		// ctx.refresh_notifications.
		documents_view(const render_context& ctx, document_db& db);
		// Draws from `reads` (read for ctx.session's account this event); the
		// headings are read here. After recording the visit it calls `seen`
		// (whether the visit was recorded), when given, rather than
		// ctx.refresh_notifications: a recorded visit leaves nothing unseen,
		// so the caller can redraw the bell and the link from what it already
		// read. `reads` is taken by value: `seen` may drop the caller's copy
		// (northtown_app's counts, reset by a refresh).
		documents_view(const render_context& ctx, document_db& db, documents_reads reads,
		               std::function<void(bool recorded)> seen);
	};

	// The member area's #member-documents as documents_link_for(counted)
	// says: its class on or off, and its name (an aria-label over the word
	// "Documents").
	void show_documents_link(Wt::WAnchor* link, std::size_t counted);

	// show_documents_link only when `counted` differs from `drawn` (nullopt:
	// never drawn), which it then records; answers whether it drew. A tick
	// asks it every time, so an unchanged count sends nothing.
	bool update_documents_link(Wt::WAnchor* link, std::optional<std::size_t>& drawn, std::size_t counted);
} // namespace documents
