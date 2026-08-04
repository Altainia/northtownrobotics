#include "content_page.hpp"

#include <Wt/WText.h>

#include "widgets/section_renderers.hpp"

content_page::content_page(const page_entry& page, const render_context& ctx, bool show_unpublished_banner)
{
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
			addWidget(std::move(widget));
		}
	}
}
