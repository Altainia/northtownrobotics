#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <cstddef>
#include <optional>

#include "documents/document_db.hpp"

struct render_context; // widgets/render_context.hpp

namespace documents
{
	// /documents (spec 2026-12-07-team-documents-design.md, "Who sees what"
	// and "The member area"): one h1, "Documents" (#documents-heading); an h2
	// per heading holding anything the viewer may open (documents::may_open),
	// in the headings' order, and a list of those documents in theirs. Each is
	// its title as a page link to /document/<id> (a download, never a new
	// tab), its description when it has one, "<type label>, <size>", and, for
	// an administer_site holder whose own role is not in the document's set,
	// its "Visible to: …" line. With nothing to open, #documents-empty says so.
	//
	// Read once, at construction: a role or a set changed since shows at the
	// next load, and the download itself re-checks on every request.
	class documents_view: public Wt::WContainerWidget
	{
	public:
		documents_view(const render_context& ctx, document_db& db);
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
