#include "content_page.hpp"

#include <Wt/WText.h>

#include "widgets/section_renderers.hpp"

content_page::content_page(const page_entry& page, const render_context& ctx)
{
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
