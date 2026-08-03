#include "section_renderers.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <iostream>

#include "alumni_section.hpp"
#include "asset_image.hpp"
#include "contact_form_section.hpp"
#include "content/markdown.hpp"
#include "members_section.hpp"
#include "schedule_section.hpp"
#include "sponsors_section.hpp"
#include "staff_section.hpp"

namespace
{
	// Headings inside a section are h2: the page title owns the single h1, and
	// heading levels must not skip.
	void add_heading(Wt::WContainerWidget* parent, const std::string& text)
	{
		if(text.empty())
		{
			return;
		}
		auto* const heading = parent->addNew<Wt::WText>(text);
		heading->setInline(false);
		heading->setHtmlTagName("h2");
	}

	void add_body(Wt::WContainerWidget* parent, const std::string& markdown)
	{
		if(markdown.empty())
		{
			return;
		}
		auto* const body = parent->addNew<Wt::WText>(content::markdown_to_html(markdown), Wt::TextFormat::XHTML);
		body->setInline(false);
		body->setStyleClass("prose");
	}

	std::unique_ptr<Wt::WWidget> render_hero(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-hero");

		if(!section.asset_key.empty())
		{
			container->addWidget(make_asset_image(media, section.asset_key));
		}
		add_heading(container.get(), section.heading);
		add_body(container.get(), section.body);
		return container;
	}

	std::unique_ptr<Wt::WWidget> render_text(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-text");

		add_heading(container.get(), section.heading);
		add_body(container.get(), section.body);
		if(!section.asset_key.empty())
		{
			container->addWidget(make_asset_image(media, section.asset_key));
		}
		return container;
	}

	// Cards read their items from the Markdown body: each top-level list item
	// becomes a card. Keeping the structure in the body means the CMS in
	// sub-project 3 edits one field rather than a nested editor.
	std::unique_ptr<Wt::WWidget> render_cards(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-cards");

		add_heading(container.get(), section.heading);

		auto* const grid = container->addNew<Wt::WContainerWidget>();
		grid->setStyleClass("card-grid");
		auto* const body = grid->addNew<Wt::WText>(content::markdown_to_html(section.body), Wt::TextFormat::XHTML);
		body->setInline(false);

		if(!section.asset_key.empty())
		{
			container->addWidget(make_asset_image(media, section.asset_key));
		}
		return container;
	}

	// A gallery section names an album in its asset_key field; the images come
	// from media_item rows, so no image reference lives in tier 1.
	std::unique_ptr<Wt::WWidget> render_gallery(const section_entry& section, media_db& media)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-gallery");

		add_heading(container.get(), section.heading);
		add_body(container.get(), section.body);

		auto* const grid = container->addNew<Wt::WContainerWidget>();
		grid->setStyleClass("gallery-grid");

		for(const auto& item: media.load_album(section.asset_key))
		{
			auto* const figure = grid->addNew<Wt::WContainerWidget>();
			figure->setHtmlTagName("figure");
			figure->addWidget(make_asset_image(media, item.asset_key));

			if(!item.caption.empty())
			{
				auto* const caption = figure->addNew<Wt::WText>(item.caption);
				caption->setInline(false);
				caption->setHtmlTagName("figcaption");
			}
		}
		return container;
	}
} // namespace

std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx)
{
	if(section.type == "hero")
	{
		return render_hero(section, ctx.media);
	}
	if(section.type == "text")
	{
		return render_text(section, ctx.media);
	}
	if(section.type == "cards")
	{
		return render_cards(section, ctx.media);
	}
	if(section.type == "gallery")
	{
		return render_gallery(section, ctx.media);
	}
	if(section.type == "schedule" || section.type == "upcoming")
	{
		return make_schedule_section(section, ctx.content);
	}
	if(section.type == "alumni")
	{
		return make_alumni_section(section, ctx.media);
	}
	if(section.type == "staff")
	{
		return make_staff_section(section, ctx.media);
	}
	if(section.type == "sponsors")
	{
		return make_sponsors_section(section, ctx.content, ctx.media);
	}
	if(section.type == "contact_form")
	{
		return make_contact_form_section(section, ctx.contact_store, ctx.contact_limiter, ctx.source_ip);
	}
	if(section.type == "members_gate")
	{
		// Copies source_ip and the callbacks: ctx is a stack temporary that is
		// gone by the time a click handler runs.
		return make_members_section(section,
		                            ctx.users,
		                            ctx.session,
		                            ctx.login_ip_limiter,
		                            ctx.login_username_limiter,
		                            ctx.source_ip,
		                            ctx.on_signed_in,
		                            ctx.on_signed_out);
	}

	std::cerr << "content: unknown section type '" << section.type << "' on page_id " << section.page_id << "\n";
	return nullptr;
}
