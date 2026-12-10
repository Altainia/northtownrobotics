#include "content_page.hpp"

#include <Wt/WText.h>

#include "widgets/members_section.hpp"
#include "widgets/section_renderers.hpp"
#include "widgets/ui_text.hpp"

content_page::content_page(const page_entry& page, const render_context& ctx, std::string_view admin_notice)
{
	live_images live{ctx.media};
	build(page, ctx.content.load_sections(page.id), ctx, live, admin_notice, render_mode::live);
}

content_page::content_page(const page_entry&                 page,
                           const std::vector<section_entry>& sections,
                           const render_context&             ctx,
                           image_source&                     images,
                           std::string_view                  admin_notice,
                           render_mode                       mode)
{
	build(page, sections, ctx, images, admin_notice, mode);
}

void content_page::build(const page_entry&                 page,
                         const std::vector<section_entry>& sections,
                         const render_context&             ctx,
                         image_source&                     images,
                         std::string_view                  admin_notice,
                         render_mode                       mode)
{
	// The class the stylesheet centers the title by, in the same column as
	// the sections (_sections.scss).
	setStyleClass("content-page");

	// Before the h1: a p, not a heading, or a banner promoted to a heading
	// would put an h2 above the page's only h1 and break heading order.
	if(!admin_notice.empty())
	{
		ui::add_tagged(this, "p", admin_notice, "draft-banner");
	}

	// Exactly one h1 per page, and it is the page title.
	auto* const heading = addNew<Wt::WText>();
	// Plain, before the text: stored text a person typed, shown as
	// typed, never as markup (ui_text.hpp).
	ui::set_plain_text(heading, page.title);
	heading->setInline(false);
	heading->setHtmlTagName("h1");
	heading->setStyleClass("page-title");
	heading->setId(std::string{content_page_title_id});

	section_numbering numbering;
	for(const auto& section: sections)
	{
		if(auto widget = render_section(section, ctx, images, mode, &numbering); widget)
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
