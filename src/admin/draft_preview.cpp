#include "draft_preview.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <iostream>
#include <optional>
#include <string_view>

#include "admin/draft_db.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/page_editor.hpp"
#include "auth/capability.hpp"
#include "media/image_source.hpp"
#include "pages/content_page.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view note_draft      = "Preview of a draft — not on the site";
		constexpr std::string_view note_live       = "There is no draft; this is the live page";
		constexpr std::string_view note_unreadable = "The draft could not be read; this is the live page";

		// The frame: a note above the page with its own heading, so it is a
		// landmark-like stop of its own rather than a line run into the page.
		// An h2, not an h1: the page's own title stays the one h1.
		void add_note(Wt::WContainerWidget* parent, std::string_view words, const std::string& slug)
		{
			auto* const note = parent->addNew<Wt::WContainerWidget>();
			note->setStyleClass("preview-note");
			note->setAttributeValue("role", "note");
			note->setId("preview-note");

			auto* const heading = ui::add_heading(note, "h2", words);
			heading->setId("preview-note-heading");
			note->setAttributeValue("aria-labelledby", "preview-note-heading");

			// A page link, so the editor opens in this tab or a new one, with
			// or without JavaScript, and never carries this tab's session id.
			auto* const back = note->addNew<Wt::WAnchor>(ui::page_link(editor_path(slug)));
			back->setId("preview-back");
			ui::add_text(back, "Back to the editor");
		}

		bool may_preview(const auth::session_data& session)
		{
			return auth::can(session.capabilities, auth::capability::draft_content) || auth::can(session.capabilities, auth::capability::administer_site);
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_page_preview(const std::string& slug, const render_context& ctx)
	{
		if(!may_preview(ctx.session))
		{
			return nullptr;
		}
		const auto live = ctx.content.find_page(slug);
		if(!live.has_value())
		{
			return nullptr;
		}

		auto screen = std::make_unique<Wt::WContainerWidget>();
		screen->setStyleClass("draft-preview");

		const auto                   draft = ctx.drafts.find(entity_kind::page, live->id);
		std::optional<page_snapshot> snap;
		if(draft.has_value())
		{
			snap = page_from_json(draft->payload.snapshot_json);
			if(!snap.has_value())
			{
				std::cerr << "admin: the draft of page '" << slug << "' could not be parsed; previewing the live page\n";
			}
		}

		live_images base{ctx.media};
		if(!snap.has_value())
		{
			add_note(screen.get(), draft.has_value() ? note_unreadable : note_live, slug);
			screen->addNew<content_page>(*live, ctx.content.load_sections(live->id), ctx, base, std::string_view{}, render_mode::preview);
			return screen;
		}

		add_note(screen.get(), note_draft, slug);
		// The live row's identity; everything a visitor reads, the draft's.
		auto page = snap->page;
		page.id   = live->id;
		page.slug = live->slug;

		// Every image is looked up while content_page is built, so the
		// overlay (which holds a reference to the draft's payload) is not
		// needed after this returns.
		draft_images images{base, ctx.tray, draft->payload};
		// page_from_json hands the sections back in ordinal order.
		screen->addNew<content_page>(page, snap->sections, ctx, images, std::string_view{}, render_mode::preview);
		return screen;
	}
} // namespace admin
