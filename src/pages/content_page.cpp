#include "content_page.hpp"

#include <Wt/WText.h>

#include "widgets/members_section.hpp"
#include "widgets/section_renderers.hpp"
#include "widgets/ui_text.hpp"

content_page::content_page(const page_entry& page, const render_context& ctx, bool show_unpublished_banner)
{
	// The class the stylesheet centers the title by, in the same column as
	// the sections (_sections.scss).
	setStyleClass("content-page");

	// Before the h1: a p, not a heading, or a banner promoted to a heading
	// would put an h2 above the page's only h1 and break heading order.
	if(show_unpublished_banner)
	{
		auto* const banner =
		  addNew<Wt::WText>("Not published — only administrators can see this page.", Wt::TextFormat::Plain);
		banner->setInline(false);
		banner->setHtmlTagName("p");
		banner->setStyleClass("draft-banner");
	}

	// Exactly one h1 per page, and it is the page title.
	auto* const heading = addNew<Wt::WText>(page.title);
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");

	for(const auto& section: ctx.content.load_sections(page.id))
	{
		if(auto widget = render_section(section, ctx); widget)
		{
			// The members gate owns this page's heading while someone is
			// signed in ("My account"), and changes it when they sign in or
			// out here without a reload: it is still the one h1.
			if(auto* const members = dynamic_cast<members_section*>(widget.get()); members != nullptr)
			{
				members->bind_page_heading(heading, page.title);
			}
			addWidget(std::move(widget));
		}
	}
}
