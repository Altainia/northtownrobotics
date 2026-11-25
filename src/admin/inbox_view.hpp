#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// The contact inbox: list at /admin/inbox, one submission at
	// /admin/inbox/<id>.
	//
	// This is the only screen in the application rendering genuinely
	// attacker-controlled text. Every field of a submission goes through
	// admin::set_plain_text, which sets TextFormat::Plain BEFORE setText() —
	// the reverse order parses the string in XHTML mode and silently drops
	// flagged markup from the stored value. That ordering shipped wrong four
	// times in sub-project 2; tests/test_inbox_view.cpp pins it here with an
	// actual <script> tag.
	//
	// Submissions never touch content::markdown_to_html.
	//
	// show_handled is /admin/inbox/all: every submission, handled or not. The
	// default, /admin/inbox, is the unhandled ones only.
	std::unique_ptr<Wt::WWidget> make_inbox_list(const render_context& ctx, bool show_handled = false);

	// nullptr when no submission has that id, which routing turns into the
	// site's 404.
	std::unique_ptr<Wt::WWidget> make_inbox_detail(long long id, const render_context& ctx);
} // namespace admin
