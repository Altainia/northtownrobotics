#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "admin/entity_snapshot.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// The pages screen: every page, with the word "Published" or "Draft" and a
	// link into the editor.
	std::unique_ptr<Wt::WWidget> make_page_list(const render_context& ctx);

	// One page's own fields and its sections, edited inline. Null when no page
	// has that slug, which routing turns into the site's 404 rather than an
	// empty frame that looks like a working screen.
	std::unique_ptr<Wt::WWidget> make_page_editor(const std::string& slug, const render_context& ctx);

	// The revision summary: which fields a save actually changed.
	//
	// A history screen is only useful if a row says what happened. "Edited
	// page" on every row is a log, not a history. Never empty — a save that
	// changed nothing is still worth seeing, because "someone pressed Save and
	// nothing moved" is itself an answer to "why does this look wrong".
	std::string describe_page_change(const page_snapshot& before, const page_snapshot& after);
} // namespace admin
