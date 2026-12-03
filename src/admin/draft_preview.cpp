#include "draft_preview.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <string_view>

#include "admin/admin_routes.hpp"
#include "admin/draft_db.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/image_picker.hpp"
#include "admin/page_editor.hpp"
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "media/image_source.hpp"
#include "pages/content_page.hpp"
#include "pages/robot_page.hpp"
#include "widgets/date_text.hpp"
#include "widgets/page_link.hpp"
#include "widgets/schedule_section.hpp"
#include "widgets/sponsors_section.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view note_draft     = "Preview of a draft — not on the site";
		constexpr std::string_view withheld_words = "An image a coach set here.";

		// The note over a preview that draws no draft (there is none, or it
		// cannot be read): what is drawn is the row as it stands, which is on
		// the site only when it is live. "The live page" for a live page;
		// a robot, sponsor or event is not a page of its own, and a row not
		// on the site is nobody's live anything.
		std::string as_saved_note(std::string_view noun, bool unreadable, bool live)
		{
			const std::string lead = unreadable ? "The draft could not be read; " : "There is no draft; ";
			if(!live)
			{
				return lead + "this is the " + std::string{noun} + " as saved — it is not on the site";
			}
			if(noun == "page")
			{
				return lead + "this is the live page";
			}
			return lead + "this is the " + std::string{noun} + " as it is on the site";
		}

		// The frame: a note above the page with its own heading, so it is a
		// landmark-like stop of its own rather than a line run into the page.
		// An h2, not an h1: the page's own title stays the one h1.
		void add_note(Wt::WContainerWidget* parent, std::string_view words, const std::string& editor)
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
			auto* const back = note->addNew<Wt::WAnchor>(ui::page_link(editor));
			back->setId("preview-back");
			ui::add_text(back, "Back to the editor");
		}

		bool may_preview(const auth::session_data& session)
		{
			return auth::can(session.capabilities, auth::capability::draft_content) || auth::can(session.capabilities, auth::capability::administer_site);
		}

		// The live image list with the album a robot draft's new slug names
		// as publishing will leave it: the album moves on publish (before the
		// draft's album changes, which name the new slug, are applied), so the
		// new slug's album is the live album the robot has now, renamed, plus
		// whatever the new slug's album already holds. robot_album_move_refusal
		// refuses a publish where both hold photos, so at most one of the two
		// is non-empty in a draft that can be published.
		class renamed_album final: public image_source
		{
		public:
			renamed_album(image_source& base, std::string live_name, std::string draft_name):
			  m_base{base}, m_live_name{std::move(live_name)}, m_draft_name{std::move(draft_name)}
			{}

			std::optional<asset_entry> find_asset(const std::string& key) override { return m_base.find_asset(key); }
			std::vector<media_item_entry> load_album(const std::string& album) override
			{
				if(album != m_draft_name)
				{
					return m_base.load_album(album);
				}
				auto items = m_base.load_album(m_live_name);
				for(auto& item: items)
				{
					item.album = m_draft_name;
				}
				std::ranges::copy(m_base.load_album(m_draft_name), std::back_inserter(items));
				return items;
			}
			std::string url_for(const asset_entry& a) override { return m_base.url_for(a); }
			void        begin_section(long long id) override { m_base.begin_section(id); }
			void        begin_item(const std::string& where) override { m_base.begin_item(where); }
			std::optional<std::string> withheld(const std::string& key) override { return m_base.withheld(key); }

		private:
			image_source& m_base;
			std::string   m_live_name;
			std::string   m_draft_name;
		};

		// The images one preview draws through: the image list, under the
		// draft's overlay when there is a readable draft, and for a drafter
		// under withholding_images, so only the images drafter_visible_keys
		// names are drawn; any other (one a coach set, say a staff photo) is
		// words in its place, with no picture and no alt text (drafts spec
		// anti-goals). Every image is looked up while the renderer is built,
		// so this lives only as long as that call.
		class preview_images
		{
		public:
			// `album_rename`: {live name, draft name}, a robot draft's slug
			// change (renamed_album).
			preview_images(const render_context& ctx, const draft_payload* payload,
			               std::optional<std::pair<std::string, std::string>> album_rename = std::nullopt):
			  m_live{ctx.media}
			{
				m_top = &m_live;
				if(album_rename.has_value() && album_rename->first != album_rename->second)
				{
					m_renamed.emplace(m_live, album_rename->first, album_rename->second);
					m_top = &*m_renamed;
				}
				if(payload != nullptr)
				{
					m_draft.emplace(*m_top, ctx.tray, *payload);
					m_top = &*m_draft;
				}
				if(!auth::can(ctx.session.capabilities, auth::capability::administer_site))
				{
					m_withholding.emplace(*m_top, drafter_visible_keys(ctx), std::string{withheld_words});
					m_top = &*m_withholding;
				}
			}
			preview_images(const preview_images&)            = delete;
			preview_images& operator=(const preview_images&) = delete;

			image_source& get() { return *m_top; }

		private:
			live_images                       m_live;
			std::optional<renamed_album>      m_renamed;
			std::optional<draft_images>       m_draft;
			std::optional<withholding_images> m_withholding;
			image_source*                     m_top{nullptr};
		};

		// What a robot, sponsor or event preview draws: the draft's entry
		// when it parses, else the live row, and which note says so.
		template<typename Entry>
		struct preview_subject
		{
			Entry                       entry;
			std::string                 note;
			std::optional<draft_entry>  draft;
			bool                        drafted{false};
			const draft_payload*        payload() const { return drafted ? &draft->payload : nullptr; }
		};

		template<typename Entry, typename Parse>
		preview_subject<Entry> subject_of(const render_context& ctx, entity_kind kind, const Entry& live, Parse parse)
		{
			const auto             noun = to_string(kind);
			preview_subject<Entry> out{live, as_saved_note(noun, false, live.published), ctx.drafts.find(kind, live.id)};
			if(!out.draft.has_value())
			{
				return out;
			}
			const auto parsed = parse(out.draft->payload.snapshot_json);
			if(!parsed.has_value())
			{
				std::cerr << "admin: the draft of " << noun << " " << live.id
				          << " could not be parsed; previewing the row as saved\n";
				out.note = as_saved_note(noun, true, live.published);
				return out;
			}
			out.entry    = *parsed;
			// The live row's identity; everything a visitor reads, the draft's.
			out.entry.id = live.id;
			out.note     = std::string{note_draft};
			out.drafted  = true;
			return out;
		}

		std::string item_editor_path(screen list, long long id)
		{
			return std::format("{}/{}", path_for(list), id);
		}

		std::unique_ptr<Wt::WContainerWidget> make_screen()
		{
			auto screen = std::make_unique<Wt::WContainerWidget>();
			screen->setStyleClass("draft-preview");
			return screen;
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

		auto screen = make_screen();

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

		if(!snap.has_value())
		{
			add_note(screen.get(), as_saved_note("page", draft.has_value(), live->published), editor_path(slug));
			preview_images images{ctx, nullptr};
			screen->addNew<content_page>(*live, ctx.content.load_sections(live->id), ctx, images.get(), std::string_view{},
			                             render_mode::preview);
			return screen;
		}

		add_note(screen.get(), note_draft, editor_path(slug));
		// The live row's identity; everything a visitor reads, the draft's.
		auto page = snap->page;
		page.id   = live->id;
		page.slug = live->slug;

		preview_images images{ctx, &draft->payload};
		// page_from_json hands the sections back in ordinal order.
		screen->addNew<content_page>(page, snap->sections, ctx, images.get(), std::string_view{}, render_mode::preview);
		return screen;
	}

	std::unique_ptr<Wt::WWidget> make_robot_preview(long long id, const render_context& ctx)
	{
		if(!may_preview(ctx.session))
		{
			return nullptr;
		}
		const auto live = ctx.content.find_robot_by_id(id);
		if(!live.has_value())
		{
			return nullptr;
		}

		const auto subject = subject_of(ctx, entity_kind::robot, *live, robot_from_json);

		auto view = make_screen();
		add_note(view.get(), subject.note, item_editor_path(screen::robots, id));
		// The gallery as publishing will leave it: the live album (under the
		// slug the robot has now) moved to the draft's slug, with the draft's
		// album changes, which name the draft's slug.
		preview_images images{ctx, subject.payload(), std::pair{live->slug, subject.entry.slug}};
		view->addNew<robot_page>(subject.entry, images.get(), ctx.site_url);
		return view;
	}

	std::unique_ptr<Wt::WWidget> make_sponsor_preview(long long id, const render_context& ctx)
	{
		if(!may_preview(ctx.session))
		{
			return nullptr;
		}
		const auto live = ctx.content.find_sponsor_by_id(id);
		if(!live.has_value())
		{
			return nullptr;
		}

		const auto subject = subject_of(ctx, entity_kind::sponsor, *live, sponsor_from_json);

		auto view = make_screen();
		add_note(view.get(), subject.note, item_editor_path(screen::sponsors, id));
		// The public Sponsors page's shape: its title the one h1, and the
		// section with no heading of its own, so the tiers are h2s.
		ui::add_heading(view.get(), "h1", "Sponsors");
		section_entry section;
		section.type = "sponsors";
		preview_images images{ctx, subject.payload()};
		view->addWidget(make_sponsors_section(section, ctx.content, images.get(), ctx.site_url, subject.entry));
		return view;
	}

	std::unique_ptr<Wt::WWidget> make_event_preview(long long id, const render_context& ctx)
	{
		if(!may_preview(ctx.session))
		{
			return nullptr;
		}
		const auto live = ctx.content.find_event_by_id(id);
		if(!live.has_value())
		{
			return nullptr;
		}

		const auto subject = subject_of(ctx, entity_kind::event, *live, event_from_json);
		const auto zone    = attendance::team_zone().value_or(nullptr);
		const auto now     = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());

		auto view = make_screen();
		add_note(view.get(), subject.note, item_editor_path(screen::events, id));
		ui::add_heading(view.get(), "h1", "Events");

		// The same wall-clock test the "upcoming" section applies.
		if(subject.entry.starts_at >= ui::wall_clock(now, zone))
		{
			section_entry upcoming;
			upcoming.type    = "upcoming";
			upcoming.heading = "Upcoming Events";
			view->addWidget(make_schedule_section(upcoming, ctx.content, ctx.formats, zone, now, subject.entry));
		}
		section_entry schedule;
		schedule.type    = "schedule";
		schedule.heading = "Season Schedule";
		view->addWidget(make_schedule_section(schedule, ctx.content, ctx.formats, zone, now, subject.entry));
		return view;
	}
} // namespace admin
