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
#include <string_view>

#include "admin/admin_routes.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_item.hpp"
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
		constexpr std::string_view note_copy      = "Preview of your changes — not on the site";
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
		//
		// `copy_unreadable`: the viewer's own working copy could not be read,
		// so what is drawn is what is saved, and the note says so (the editor
		// offers Discard my changes).
		void add_note(Wt::WContainerWidget* parent, std::string_view words, const std::string& editor,
		              const std::optional<Wt::WDateTime>& copy_unreadable = std::nullopt,
		              const display::date_format&         formats         = {})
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

			if(copy_unreadable.has_value())
			{
				const auto when = ui::short_when(*copy_unreadable, formats, attendance::team_zone().value_or(nullptr));
				ui::add_paragraph(note, "Your changes from " + when +
				                          " could not be read, so this shows what is saved. The editor can discard them.")
				  ->setId("preview-note-copy");
			}
		}

		bool may_preview(const auth::session_data& session)
		{
			return auth::can(session.capabilities, auth::capability::draft_content) ||
			       auth::can(session.capabilities, auth::capability::administer_site);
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
			{
			}

			std::optional<asset_entry>    find_asset(const std::string& key) override { return m_base.find_asset(key); }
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
			std::string                       url_for(const asset_entry& a) override { return m_base.url_for(a); }
			std::optional<media::place_words> words_for(const media::place_key& place,
			                                            const std::string&      image_key) override
			{
				return m_base.words_for(place, image_key);
			}
			void                       begin_section(long long id) override { m_base.begin_section(id); }
			void                       begin_item(const std::string& where) override { m_base.begin_item(where); }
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
			// change (renamed_album). `item`: the drafted robot's or sponsor's
			// place, whose hero or logo placement the draft holds.
			preview_images(const render_context& ctx, const draft_payload* payload,
			               std::optional<std::pair<std::string, std::string>> album_rename = std::nullopt,
			               std::optional<media::place_key>                    item         = std::nullopt):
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
					m_draft.emplace(*m_top, ctx.tray, *payload, item);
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
			Entry                      entry;
			std::string                note;
			std::optional<draft_entry> draft;
			bool                       drafted{false};
			const draft_payload*       payload() const { return drafted ? &draft->payload : nullptr; }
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
			out.entry = *parsed;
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

		// ── What a preview draws ────────────────────────────────────────────

		// A page: `page` and its `sections` through `payload`'s overlay (null:
		// none), under the live row's identity.
		void draw_page(Wt::WContainerWidget* view, page_entry page, const std::vector<section_entry>& sections,
		               const draft_payload* payload, const page_entry& live, const render_context& ctx)
		{
			// The live row's identity; everything a visitor reads, the draft's.
			page.id   = live.id;
			page.slug = live.slug;
			preview_images images{ctx, payload};
			view->addNew<content_page>(page, sections, ctx, images.get(), std::string_view{}, render_mode::preview);
		}

		// A robot: its robot page, the gallery as publishing will leave it:
		// the live album (under the slug the robot has now) moved to the
		// drawn slug, with the album changes, which name the drawn slug.
		void draw_item(Wt::WContainerWidget* view, const robot_entry& entry, const robot_entry& live,
		               const draft_payload* payload, const render_context& ctx)
		{
			// entry.id, as robot_page keys the place it asks words_for about
			// (subject_of gave the drawn entry the live row's id).
			preview_images images{ctx, payload, std::pair{live.slug, entry.slug},
			                      media::place_key{.kind = media::place_kind::robot, .id = entry.id}};
			view->addNew<robot_page>(entry, images.get(), ctx.site_url);
		}

		// A sponsor: the public Sponsors page's shape, its title the one h1
		// and the section with no heading of its own (so the tiers are h2s),
		// the sponsor drawn in its tier in place of its live row (or added
		// there when it is Not on site).
		void draw_item(Wt::WContainerWidget* view, const sponsor_entry& drawn, const sponsor_entry& live,
		               const draft_payload* payload, const render_context& ctx)
		{
			// Where Publish puts it: its place in the list, or the end of a
			// tier the draft changes (a draft holds no order).
			auto entry       = drawn;
			entry.sort_order = ctx.content.sponsor_order_for(live.id, entry.tier);
			ui::add_heading(view, "h1", "Sponsors");
			section_entry section;
			section.type = "sponsors";
			// entry.id, as the sponsors section keys the place it asks
			// words_for about.
			preview_images images{ctx, payload, std::nullopt,
			                      media::place_key{.kind = media::place_kind::sponsor, .id = entry.id}};
			view->addWidget(make_sponsors_section(section, ctx.content, images.get(), ctx.site_url, entry));
		}

		// An event: the season schedule with the event in place of its live
		// row, after an "Upcoming Events" list while the event has not ended.
		void draw_item(Wt::WContainerWidget* view, const event_entry& entry, const event_entry&, const draft_payload*,
		               const render_context& ctx)
		{
			const auto zone = attendance::team_zone().value_or(nullptr);
			const auto now  = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now());
			ui::add_heading(view, "h1", "Events");
			// The same wall-clock test the "upcoming" section applies: upcoming
			// or happening now. With no team zone, UTC's wall clock.
			if(content::phase_of(entry, ui::wall_clock(now, zone)) != content::event_phase::ended)
			{
				section_entry upcoming;
				upcoming.type    = "upcoming";
				upcoming.heading = "Upcoming Events";
				view->addWidget(make_schedule_section(upcoming, ctx.content, ctx.formats, zone, now, entry));
			}
			section_entry schedule;
			schedule.type    = "schedule";
			schedule.heading = "Season Schedule";
			view->addWidget(make_schedule_section(schedule, ctx.content, ctx.formats, zone, now, entry));
		}

		// The draft preview's contents: its note, then the page's draft, or
		// the live page with no draft (or one that cannot be read).
		void fill_page_preview(Wt::WContainerWidget* view, const page_entry& live, const render_context& ctx,
		                       const std::optional<Wt::WDateTime>& copy_unreadable = std::nullopt)
		{
			const auto                   draft = ctx.drafts.find(entity_kind::page, live.id);
			std::optional<page_snapshot> snap;
			if(draft.has_value())
			{
				snap = page_from_json(draft->payload.snapshot_json);
				if(!snap.has_value())
				{
					std::cerr << "admin: the draft of page '" << live.slug
					          << "' could not be parsed; previewing the live page\n";
				}
			}
			if(!snap.has_value())
			{
				add_note(view, as_saved_note("page", draft.has_value(), live.published), editor_path(live.slug),
				         copy_unreadable, ctx.formats);
				draw_page(view, live, ctx.content.load_sections(live.id), nullptr, live, ctx);
				return;
			}
			add_note(view, note_draft, editor_path(live.slug), copy_unreadable, ctx.formats);
			// page_from_json hands the sections back in ordinal order.
			draw_page(view, snap->page, snap->sections, &draft->payload, live, ctx);
		}

		// The same for a robot, a sponsor or an event: the item's draft, or
		// its live row. The live row's id stays; everything a visitor reads
		// is the draft's.
		template<typename Entry>
		void fill_item_preview(Wt::WContainerWidget* view, const Entry& live, const render_context& ctx,
		                       const std::optional<Wt::WDateTime>& copy_unreadable = std::nullopt)
		{
			using traits       = item_traits<Entry>;
			const auto subject = subject_of(ctx, traits::kind, live, traits::parse);
			add_note(view, subject.note, item_editor_path(traits::list, live.id), copy_unreadable, ctx.formats);
			draw_item(view, subject.entry, live, subject.payload(), ctx);
		}
	} // namespace

	namespace
	{
		// The viewer's own working copy of the item, and whether it reads:
		// never anyone else's (the owner is the session's account).
		std::optional<unsaved_copy> own_copy(const render_context& ctx, entity_kind kind, long long id)
		{
			if(ctx.session.user_id == 0)
			{
				return std::nullopt;
			}
			return ctx.drafts.find_unsaved(ctx.session.user_id, kind, id);
		}

		void log_unreadable_copy(std::string_view noun, std::string_view what)
		{
			std::cerr << "admin: a working copy of " << noun << " " << what
			          << " could not be parsed; previewing what is saved\n";
		}

		// /preview: the viewer's copy, else the draft, else the live page.
		void fill_page_yours(Wt::WContainerWidget* view, const page_entry& live, const render_context& ctx)
		{
			const auto copy = own_copy(ctx, entity_kind::page, live.id);
			if(!copy.has_value())
			{
				fill_page_preview(view, live, ctx);
				return;
			}
			const auto snap = page_from_json(copy->payload.snapshot_json);
			if(!snap.has_value())
			{
				log_unreadable_copy("page", live.slug);
				fill_page_preview(view, live, ctx, copy->saved_at);
				return;
			}
			add_note(view, note_copy, editor_path(live.slug));
			draw_page(view, snap->page, snap->sections, &copy->payload, live, ctx);
		}

		// The same for a robot, a sponsor or an event. The live row's id
		// stays; everything a visitor reads is the copy's.
		template<typename Entry>
		void fill_item_yours(Wt::WContainerWidget* view, const Entry& live, const render_context& ctx)
		{
			using traits    = item_traits<Entry>;
			const auto copy = own_copy(ctx, traits::kind, live.id);
			if(!copy.has_value())
			{
				fill_item_preview(view, live, ctx);
				return;
			}
			auto entry = traits::parse(copy->payload.snapshot_json);
			if(!entry.has_value())
			{
				log_unreadable_copy(to_string(traits::kind), std::to_string(live.id));
				fill_item_preview(view, live, ctx, copy->saved_at);
				return;
			}
			entry->id = live.id;
			add_note(view, note_copy, item_editor_path(traits::list, live.id));
			draw_item(view, *entry, live, &copy->payload, ctx);
		}

		// Which preview an entry point draws.
		enum class preview_of
		{
			// /preview: the viewer's own copy, else the draft, else live.
			yours,
			// /preview/draft: the shared draft, and nothing (the 404)
			// without one.
			draft,
		};

		std::unique_ptr<Wt::WWidget> page_preview(const std::string& slug, const render_context& ctx, preview_of which)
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
			if(which == preview_of::draft && !ctx.drafts.find(entity_kind::page, live->id).has_value())
			{
				return nullptr;
			}
			auto view = make_screen();
			if(which == preview_of::yours)
			{
				fill_page_yours(view.get(), *live, ctx);
			}
			else
			{
				fill_page_preview(view.get(), *live, ctx);
			}
			return view;
		}

		template<typename Entry>
		std::unique_ptr<Wt::WWidget> item_preview(long long id, const render_context& ctx, preview_of which)
		{
			using traits = item_traits<Entry>;
			if(!may_preview(ctx.session))
			{
				return nullptr;
			}
			const auto live = traits::find(ctx.content, id);
			if(!live.has_value())
			{
				return nullptr;
			}
			if(which == preview_of::draft && !ctx.drafts.find(traits::kind, id).has_value())
			{
				return nullptr;
			}
			auto view = make_screen();
			if(which == preview_of::yours)
			{
				fill_item_yours(view.get(), *live, ctx);
			}
			else
			{
				fill_item_preview(view.get(), *live, ctx);
			}
			return view;
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_page_preview(const std::string& slug, const render_context& ctx)
	{
		return page_preview(slug, ctx, preview_of::yours);
	}

	std::unique_ptr<Wt::WWidget> make_page_draft_preview(const std::string& slug, const render_context& ctx)
	{
		return page_preview(slug, ctx, preview_of::draft);
	}

	std::unique_ptr<Wt::WWidget> make_robot_preview(long long id, const render_context& ctx)
	{
		return item_preview<robot_entry>(id, ctx, preview_of::yours);
	}

	std::unique_ptr<Wt::WWidget> make_sponsor_preview(long long id, const render_context& ctx)
	{
		return item_preview<sponsor_entry>(id, ctx, preview_of::yours);
	}

	std::unique_ptr<Wt::WWidget> make_event_preview(long long id, const render_context& ctx)
	{
		return item_preview<event_entry>(id, ctx, preview_of::yours);
	}

	std::unique_ptr<Wt::WWidget> make_robot_draft_preview(long long id, const render_context& ctx)
	{
		return item_preview<robot_entry>(id, ctx, preview_of::draft);
	}

	std::unique_ptr<Wt::WWidget> make_sponsor_draft_preview(long long id, const render_context& ctx)
	{
		return item_preview<sponsor_entry>(id, ctx, preview_of::draft);
	}

	std::unique_ptr<Wt::WWidget> make_event_draft_preview(long long id, const render_context& ctx)
	{
		return item_preview<event_entry>(id, ctx, preview_of::draft);
	}
} // namespace admin
