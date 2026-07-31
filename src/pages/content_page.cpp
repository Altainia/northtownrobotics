#include "content_page.hpp"

#include <Wt/WText.h>

#include "widgets/section_renderers.hpp"

content_page::content_page(const page_entry&      page,
                           content_db&            content,
                           media_db&              media,
                           contact_db&            contact_store,
                           contact::rate_limiter& limiter,
                           const std::string&     source_ip)
{
	// Exactly one h1 per page, and it is the page title.
	auto* const heading = addNew<Wt::WText>(page.title);
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");

	for(const auto& section: content.load_sections(page.id))
	{
		if(auto widget = render_section(section, content, media, contact_store, limiter, source_ip); widget)
		{
			addWidget(std::move(widget));
		}
	}
}
