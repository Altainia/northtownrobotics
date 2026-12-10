#include "section_renderers.hpp"

#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <iostream>
#include <utility>
#include <vector>

#include "attendance/team_clock.hpp"
#include "alumni_section.hpp"
#include "asset_image.hpp"
#include "contact_form_section.hpp"
#include "content/markdown.hpp"
#include "content/gallery_display.hpp"
#include "content/section_types.hpp"
#include "widgets/gallery.hpp"
#include "members_section.hpp"
#include "schedule_section.hpp"
#include "external_links.hpp"
#include "sponsors_section.hpp"
#include "staff_section.hpp"
#include "text.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/section_heading.hpp"
#include "content/needs_input.hpp"
#include "paths.hpp"

namespace
{
	// A body that is blank or a NEEDS-INPUT marker is no body: a visitor
	// never sees the site's bookkeeping (content::is_shown_text).
	void add_body(Wt::WContainerWidget* parent, const std::string& markdown, const std::string& site_url)
	{
		if(!content::is_shown_text(markdown))
		{
			return;
		}
		auto* const body = parent->addNew<Wt::WText>(ui::render_markdown(markdown, site_url), Wt::TextFormat::XHTML);
		body->setInline(false);
		body->setStyleClass("prose");
	}

	// The section's own image, looked up ONCE: the split decision, the
	// "nothing here" decision and the image drawn all use this one result, so
	// they can never disagree (two reads of the media store with an admin's
	// delete between them handed Wt a null widget). Null for no key, a key
	// that names nothing, or a section:<id> place with no words; make_asset_image
	// logs the second, which is the line the e2e suite fails on.
	std::unique_ptr<Wt::WWidget> section_image(const section_entry& section, image_source& media)
	{
		return section.asset_key.empty()
		         ? nullptr
		         : make_asset_image(media, section.asset_key, media.words_for({.kind = ::media::place_kind::section, .id = section.id}, section.asset_key));
	}

	// Body text and exactly one image: the section's own image (asset_key),
	// drawn, and no image inside its body. Such a section is laid out side by
	// side on a wide screen, text 7/12 and image 5/12, stacked below 64rem
	// (_sections.scss, .section-split). Decided here rather than with :has()
	// in the stylesheet, because only the server can count the images a
	// Markdown body draws. A gallery or cards section never asks: an album is
	// many images, and cards are a grid.
	bool is_split(const section_entry& section, const std::unique_ptr<Wt::WWidget>& image)
	{
		return image != nullptr && content::is_shown_text(section.body) && content::count_images(section.body) == 0;
	}

	// A heading on its own is not content: a hero, text or cards section with
	// no body a visitor may see and no image that draws is not rendered.
	bool has_nothing(const section_entry& section, const std::unique_ptr<Wt::WWidget>& image)
	{
		return image == nullptr && !content::is_shown_text(section.body);
	}

	void add_image(Wt::WContainerWidget* parent, std::unique_ptr<Wt::WWidget> image)
	{
		if(image)
		{
			parent->addWidget(std::move(image));
		}
	}

	// The side-by-side layout: the heading and body in one column, the image
	// in the other, in that order whatever order the type's single-column
	// layout uses, so the text leads on a narrow screen too.
	void add_split(Wt::WContainerWidget*        container,
	               const section_entry&         section,
	               std::unique_ptr<Wt::WWidget> image,
	               const std::string&           site_url)
	{
		container->addStyleClass("section-split");
		auto* const words = container->addNew<Wt::WContainerWidget>();
		words->setStyleClass("section-split-text");
		ui::add_section_heading(words, section);
		add_body(words, section.body, site_url);

		auto* const picture = container->addNew<Wt::WContainerWidget>();
		picture->setStyleClass("section-split-media");
		picture->addWidget(std::move(image));
	}

	std::unique_ptr<Wt::WWidget> render_hero(const section_entry& section, image_source& media, const std::string& site_url)
	{
		auto image = section_image(section, media);
		if(has_nothing(section, image))
		{
			return nullptr;
		}
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-hero");

		if(is_split(section, image))
		{
			add_split(container.get(), section, std::move(image), site_url);
			return container;
		}
		add_image(container.get(), std::move(image));
		ui::add_section_heading(container.get(), section);
		add_body(container.get(), section.body, site_url);
		return container;
	}

	std::unique_ptr<Wt::WWidget> render_text(const section_entry& section, image_source& media, const std::string& site_url)
	{
		auto image = section_image(section, media);
		if(has_nothing(section, image))
		{
			return nullptr;
		}
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-text");

		if(is_split(section, image))
		{
			add_split(container.get(), section, std::move(image), site_url);
			return container;
		}
		ui::add_section_heading(container.get(), section);
		add_body(container.get(), section.body, site_url);
		add_image(container.get(), std::move(image));
		return container;
	}

	// Cards read their items from the Markdown body: each top-level list item
	// becomes a card. Keeping the structure in the body means the CMS in
	// sub-project 3 edits one field rather than a nested editor.
	std::unique_ptr<Wt::WWidget> render_cards(const section_entry& section, image_source& media, const std::string& site_url)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-cards");
		auto image = section_image(section, media);
		if(has_nothing(section, image))
		{
			return nullptr;
		}
		// A body that is only a list of links ("Our robots": each item a
		// robot's name and year) is a compact list of links, not a grid of
		// tall cards. The same markup either way; the class is the layout.
		if(content::is_link_list(section.body))
		{
			container->addStyleClass("section-links");
		}

		ui::add_section_heading(container.get(), section);

		if(content::is_shown_text(section.body))
		{
			auto* const grid = container->addNew<Wt::WContainerWidget>();
			grid->setStyleClass("card-grid");
			auto* const body = grid->addNew<Wt::WText>(ui::render_markdown(section.body, site_url), Wt::TextFormat::XHTML);
			body->setInline(false);
		}

		add_image(container.get(), std::move(image));
		return container;
	}

	// The section as a visitor reads it: a link list ("Our robots") loses the
	// line of each link to a robot page that is the 404 for them (Not on
	// site, named with a marker, or no robot at all), so the list never
	// offers a page a visitor cannot open. Only the line goes, never the
	// list. Read through ctx.content as the sponsors and schedule sections
	// already are, rather than through a callback every render_context
	// builder would have to remember: a forgotten one would show the links.
	section_entry for_visitors(const section_entry& section, content_db& store)
	{
		section_entry shown = section;
		shown.body          = content::keep_link_items(section.body,
		                                               [&store](std::string_view url)
		                                               {
			                                               const auto slug = paths::robot_slug_in(url);
			                                               if(!slug.has_value())
			                                               {
				                                               return true;
			                                               }
			                                               const auto robot = store.find_robot(std::string{*slug});
			                                               return robot.has_value() && content::is_for_visitors(*robot);
		                                               });
		return shown;
	}

	// A gallery section names an album in its asset_key field; the images come
	// from media_item rows, so no image reference lives in tier 1.
	// A preview's stand-in for a section that acts (render_mode::preview):
	// its heading, when it has one, and one sentence saying what goes here.
	std::unique_ptr<Wt::WWidget> render_stand_in(const section_entry& section, std::string_view words)
	{
		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-stand-in");
		ui::add_section_heading(container.get(), section);
		ui::add_paragraph(container.get(), words, "section-stand-in-text");
		return container;
	}

	std::unique_ptr<Wt::WWidget> render_gallery(const section_entry& section, image_source& media, const std::string& site_url,
	                                            section_numbering& numbering)
	{
		// Only the photos that resolve: a figure with no image is not drawn,
		// caption and all, and a gallery with none and no body is not drawn
		// at all — the Media page's empty years reappear with their first photo.
		const auto display = content::gallery_display_of(section.gallery_display);
		auto       photos  = ui::gallery_photos(media, section.asset_key, display);
		if(photos.empty() && !content::is_shown_text(section.body))
		{
			return nullptr;
		}

		auto container = std::make_unique<Wt::WContainerWidget>();
		container->setHtmlTagName("section");
		container->setStyleClass("section section-gallery");

		// The strip's region is named by the section's heading, or, when the
		// heading is cleared (it repeats the title), by the page's title and
		// a hidden "Photos" numbered among the page's other such strips.
		const auto prefix = section.id < 0 ? "gallery-new-" + std::to_string(-section.id)
		                                   : "gallery-" + std::to_string(section.id);
		auto* const heading = ui::add_section_heading(container.get(), section);
		const int   number  = numbering.unnamed_strips + 1;
		const auto  name_id = prefix + "-name";
		std::string labelled_by = std::string{content_page_title_id} + " " + name_id;
		std::string name        = number == 1 ? "the gallery" : "gallery " + std::to_string(number);
		if(heading != nullptr)
		{
			heading->setId(prefix + "-heading");
			labelled_by = prefix + "-heading";
			name        = section.heading;
		}
		add_body(container.get(), section.body, site_url);
		const auto* const track = ui::add_gallery(container.get(), std::move(photos), display, prefix, labelled_by, name);
		if(track != nullptr && heading == nullptr)
		{
			numbering.unnamed_strips = number;
			// Read only as the region's name (aria-labelledby reads hidden
			// text), never on its own.
			auto* const label = ui::add_tagged(container.get(), "span",
			                                   number == 1 ? std::string{"Photos"} : "Photos " + std::to_string(number),
			                                   "visually-hidden");
			label->setId(name_id);
			label->setAttributeValue("aria-hidden", "true");
		}
		return container;
	}
} // namespace

std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx)
{
	live_images live{ctx.media};
	return render_section(section, ctx, live);
}

std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx, image_source& images,
                                            render_mode mode, section_numbering* numbering)
{
	// The registry is the inventory. A type absent from it has no renderer,
	// and a renderer with no registry entry is unreachable from the editor —
	// both are the same mistake, and keeping one list means it cannot be
	// made in only one direction.
	if(content::find_section_type(section.type) == nullptr)
	{
		std::cerr << "content: unknown section type '" << section.type << "' on page_id " << section.page_id << "\n";
		return nullptr;
	}

	// Which section a draft's placements are looked up for (image_source.hpp).
	images.begin_section(section.id);

	if(section.type == "hero")
	{
		return render_hero(section, images, ctx.site_url);
	}
	if(section.type == "text")
	{
		return render_text(section, images, ctx.site_url);
	}
	if(section.type == "cards")
	{
		// An administrator's preview keeps every line, so the robot a coach
		// is about to publish is still in the list they are reviewing.
		return render_cards(mode == render_mode::live ? for_visitors(section, ctx.content) : section, images,
		                    ctx.site_url);
	}
	if(section.type == "gallery")
	{
		section_numbering alone;
		return render_gallery(section, images, ctx.site_url, numbering != nullptr ? *numbering : alone);
	}
	if(section.type == "schedule" || section.type == "upcoming")
	{
		// "Now" for Happening now and Coming up is the wall clock in the
		// team's zone; with no zone configured (null), UTC's wall clock.
		return make_schedule_section(section, ctx.content, ctx.formats, attendance::team_zone().value_or(nullptr));
	}
	if(section.type == "alumni")
	{
		return make_alumni_section(section, ctx.media, images);
	}
	if(section.type == "staff")
	{
		return make_staff_section(section, ctx.media, images);
	}
	if(section.type == "sponsors")
	{
		return make_sponsors_section(section, ctx.content, images, ctx.site_url);
	}
	if(mode == render_mode::preview && (section.type == "contact_form" || section.type == "members_gate"))
	{
		return render_stand_in(section, section.type == "contact_form" ? "The contact form appears here."
		                                                              : "The member sign-in appears here.");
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
		                            ctx.email_limiter,
		                            ctx.reset_limiter,
		                            ctx.source_ip,
		                            ctx.on_signed_in,
		                            ctx.sign_out,
		                            ctx.tasks_store,
		                            ctx.mail,
		                            ctx.site_url,
		                            ctx.on_display_prefs_saved,
		                            ctx.sign_in_notice,
		                            ctx.on_signed_out,
		                            ctx.google,
		                            ctx.google_return,
		                            ctx.account_notice);
	}

	// Unreachable: the registry check above already rejected anything with
	// no branch here. Kept as a hard failure rather than a silent nullptr so
	// a type added to the registry without a branch is caught immediately.
	std::cerr << "content: section type '" << section.type << "' is registered but has no renderer\n";
	return nullptr;
}
