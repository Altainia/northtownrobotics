#include "draft_preview.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>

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
#include "admin/draft_checks.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/draft_item.hpp"
#include "admin/draft_item_editor.hpp"
#include "admin/draft_publish.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/image_picker.hpp"
#include "admin/page_editor.hpp"
#include "admin/revocation.hpp"
#include "attendance/team_clock.hpp"
#include "auth/capability.hpp"
#include "links.hpp"
#include "media/image_source.hpp"
#include "pages/content_page.hpp"
#include "pages/robot_page.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/schedule_section.hpp"
#include "widgets/sponsors_section.hpp"
#include "widgets/status_region.hpp"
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
			std::optional<media::place_words> words_for(const media::place_key& place, const std::string& image_key) override
			{
				return m_base.words_for(place, image_key);
			}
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
			// change (renamed_album). `item`: the drafted robot's or sponsor's
			// place, whose hero or logo placement the draft holds.
			preview_images(const render_context& ctx, const draft_payload* payload,
			               std::optional<std::pair<std::string, std::string>> album_rename = std::nullopt,
			               std::optional<media::place_key>                     item         = std::nullopt):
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
		void draw_item(Wt::WContainerWidget* view, const sponsor_entry& entry, const sponsor_entry&,
		               const draft_payload* payload, const render_context& ctx)
		{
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
		void fill_page_preview(Wt::WContainerWidget* view, const page_entry& live, const render_context& ctx)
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
				add_note(view, as_saved_note("page", draft.has_value(), live.published), editor_path(live.slug));
				draw_page(view, live, ctx.content.load_sections(live.id), nullptr, live, ctx);
				return;
			}
			add_note(view, note_draft, editor_path(live.slug));
			// page_from_json hands the sections back in ordinal order.
			draw_page(view, snap->page, snap->sections, &draft->payload, live, ctx);
		}

		// The same for a robot, a sponsor or an event: the item's draft, or
		// its live row. The live row's id stays; everything a visitor reads
		// is the draft's.
		template<typename Entry>
		void fill_item_preview(Wt::WContainerWidget* view, const Entry& live, const render_context& ctx)
		{
			using traits       = item_traits<Entry>;
			const auto subject = subject_of(ctx, traits::kind, live, traits::parse);
			add_note(view, subject.note, item_editor_path(traits::list, live.id));
			draw_item(view, subject.entry, live, subject.payload(), ctx);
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
		auto view = make_screen();
		fill_page_preview(view.get(), *live, ctx);
		return view;
	}

	namespace
	{
		template<typename Entry>
		std::unique_ptr<Wt::WWidget> make_item_preview(long long id, const render_context& ctx)
		{
			if(!may_preview(ctx.session))
			{
				return nullptr;
			}
			const auto live = item_traits<Entry>::find(ctx.content, id);
			if(!live.has_value())
			{
				return nullptr;
			}
			auto view = make_screen();
			fill_item_preview(view.get(), *live, ctx);
			return view;
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_robot_preview(long long id, const render_context& ctx)
	{
		return make_item_preview<robot_entry>(id, ctx);
	}

	std::unique_ptr<Wt::WWidget> make_sponsor_preview(long long id, const render_context& ctx)
	{
		return make_item_preview<sponsor_entry>(id, ctx);
	}

	std::unique_ptr<Wt::WWidget> make_event_preview(long long id, const render_context& ctx)
	{
		return make_item_preview<event_entry>(id, ctx);
	}
	// ── The preview of unsaved changes ──────────────────────────────────────

	namespace
	{
		constexpr std::string_view unsaved_heading = "You're previewing unsaved changes.";
		constexpr std::string_view no_copy_words   = "There are no unsaved changes to preview.";
		constexpr std::string_view saved_words     = "Saved as the draft.";
		// form_dirty.js's form, and the function it calls when a leave it
		// asked about is confirmed (defined by the screen, like
		// window.ntrBoardDrop: only the server can write a JSignal's call).
		constexpr std::string_view preview_form_id = "unsaved-preview";
		constexpr std::string_view leave_function  = "ntrUnsavedLeave";

		// What one kind of item contributes to the preview of a copy: how to
		// draw it and the draft preview, Save draft's check, and Publish.
		// Every lookup is fresh, so a press sees the stores as they are now.
		class copy_subject
		{
		public:
			virtual ~copy_subject() = default;

			virtual entity_kind kind() const = 0;
			virtual long long   id() const   = 0;
			std::string         noun() const { return std::string{to_string(kind())}; }
			// The live row is still there; it is on the site.
			virtual bool exists() const = 0;
			virtual bool live() const   = 0;
			virtual std::string editor() const = 0;
			// This screen's own address, as the live row names it now (a
			// page's slug can change on publish).
			virtual std::string address() const = 0;

			virtual bool readable(const draft_payload& payload) const = 0;
			// The copy, drawn by the public renderer; `payload` readable.
			virtual void draw_copy(Wt::WContainerWidget* view, const draft_payload& payload) const = 0;
			// The draft preview's contents.
			virtual void draw_saved(Wt::WContainerWidget* view) const = 0;

			// Save draft's check of the copy against the saved draft as it is
			// now (`draft`), and the payload a save writes: the snapshot under
			// the live row's identity, a sponsor's website completed.
			struct prepared
			{
				draft_refusal refusal;
				draft_payload payload;
			};
			virtual prepared prepare(const draft_payload& payload, const std::optional<draft_entry>& draft) const = 0;

			// What leads a refusal of Save & publish, in the editor's words.
			virtual std::string     publish_lead() const = 0;
			virtual std::string     publish_question() const = 0;
			virtual publish_preview describe() const = 0;
			virtual publish_result  publish(std::optional<int> version) const = 0;
			// After a publish: what else follows it (the site's navigation).
			virtual void published() const {}
		};

		class page_copy final: public copy_subject
		{
		public:
			page_copy(const render_context& ctx, long long page_id): m_ctx{ctx}, m_id{page_id} {}

			entity_kind kind() const override { return entity_kind::page; }
			long long   id() const override { return m_id; }
			bool        exists() const override { return find().has_value(); }
			// Each tolerates a page deleted since this screen was built: not
			// live, no address (the caller asks exists() before it acts).
			bool live() const override
			{
				const auto row = find();
				return row && row->published;
			}
			std::string editor() const override
			{
				const auto row = find();
				return row ? editor_path(row->slug) : std::string{};
			}
			std::string address() const override
			{
				const auto row = find();
				return row ? unsaved_preview_path(row->slug) : std::string{};
			}

			bool readable(const draft_payload& payload) const override
			{
				return page_from_json(payload.snapshot_json).has_value();
			}

			void draw_copy(Wt::WContainerWidget* view, const draft_payload& payload) const override
			{
				const auto snap = page_from_json(payload.snapshot_json);
				draw_page(view, snap->page, snap->sections, &payload, *find(), m_ctx);
			}

			void draw_saved(Wt::WContainerWidget* view) const override
			{
				if(const auto row = find(); row.has_value())
				{
					fill_page_preview(view, *row, m_ctx);
				}
			}

			prepared prepare(const draft_payload& payload, const std::optional<draft_entry>& draft) const override
			{
				auto       snap = *page_from_json(payload.snapshot_json);
				const auto row  = *find();
				// The live row's identity and state, whatever the copy says,
				// as the editor that loads it forces them.
				snap.page.id        = row.id;
				snap.page.published = row.published;
				for(auto& section: snap.sections)
				{
					section.page_id = row.id;
				}
				prepared out{.refusal = page_draft_refusal(m_ctx, snap, payload.placements,
				                                           page_draft_base_of(m_ctx, m_id, draft)),
				             .payload = payload};
				out.payload.snapshot_json = to_json(snap);
				return out;
			}

			std::string     publish_lead() const override { return "The draft was not saved"; }
			std::string     publish_question() const override { return page_publish_question(live()); }
			publish_preview describe() const override { return describe_publish(m_ctx, m_id); }
			publish_result  publish(std::optional<int> version) const override
			{
				return publish_page_draft(m_ctx, m_id, {}, version);
			}
			void published() const override
			{
				if(m_ctx.on_nav_changed)
				{
					m_ctx.on_nav_changed();
				}
			}

		private:
			std::optional<page_entry> find() const { return m_ctx.content.find_page_by_id(m_id); }

			const render_context& m_ctx;
			long long             m_id;
		};

		template<typename Entry>
		class item_copy final: public copy_subject
		{
			using traits = item_traits<Entry>;

		public:
			item_copy(const render_context& ctx, long long id): m_ctx{ctx}, m_id{id} {}

			entity_kind kind() const override { return traits::kind; }
			long long   id() const override { return m_id; }
			bool        exists() const override { return find().has_value(); }
			bool live() const override
			{
				const auto row = find();
				return row && row->published;
			}
			std::string editor() const override { return item_editor_path(traits::list, m_id); }
			std::string address() const override { return unsaved_preview_path(traits::kind, m_id); }

			bool readable(const draft_payload& payload) const override
			{
				return traits::parse(payload.snapshot_json).has_value();
			}

			void draw_copy(Wt::WContainerWidget* view, const draft_payload& payload) const override
			{
				const auto row = *find();
				draw_item(view, owned(*traits::parse(payload.snapshot_json), row), row, &payload, m_ctx);
			}

			void draw_saved(Wt::WContainerWidget* view) const override
			{
				if(const auto row = find(); row.has_value())
				{
					fill_item_preview(view, *row, m_ctx);
				}
			}

			prepared prepare(const draft_payload& payload, const std::optional<draft_entry>& draft) const override
			{
				auto       entry = owned(*traits::parse(payload.snapshot_json), *find());
				const auto base  = item_draft_base_of<Entry>(m_ctx, m_id, draft);
				prepared   out{.refusal = item_draft_refusal(m_ctx, entry, payload.placements, *base), .payload = payload};
				if(!out.refusal)
				{
					complete_item_draft(entry, *base);
				}
				out.payload.snapshot_json = to_json(entry);
				return out;
			}

			std::string     publish_lead() const override { return "Nothing was published"; }
			std::string     publish_question() const override
			{
				return live() ? item_words<Entry>().publish_live : item_words<Entry>().publish_new;
			}
			publish_preview describe() const override { return item_words<Entry>().describe(m_ctx, m_id); }
			publish_result  publish(std::optional<int> version) const override
			{
				return item_words<Entry>().publish(m_ctx, m_id, {}, version);
			}

		private:
			std::optional<Entry> find() const { return traits::find(m_ctx.content, m_id); }

			// The live row's identity and state, whatever the copy says.
			static Entry owned(Entry entry, const Entry& row)
			{
				entry.id        = row.id;
				entry.published = row.published;
				return entry;
			}

			const render_context& m_ctx;
			long long             m_id;
		};

		using subject_maker = std::unique_ptr<copy_subject> (*)(const render_context&, long long);

		// /admin/<kind>s/<id>/preview/unsaved and /admin/pages/<slug>/preview/unsaved
		// (preview-unsaved spec): the viewer's own unsaved copy of the item,
		// drawn as the draft preview draws a draft, under a bar saying so with
		// Back to editing, Save draft and (for a publisher) Publish…. Nobody
		// else's copy is ever read: the owner is the session's account.
		//
		// The screen is a form_dirty.js form, dirty while it shows a copy and
		// marked "kept" (data-dirty-kept): the typing is stored, so reloading,
		// closing the tab and the browser's Back lose nothing and ask nothing,
		// while a link off the page asks "Discard what you've entered?" — and
		// a confirmed one calls window.ntrUnsavedLeave(href), whose JSignal
		// discards the copy here and then goes where the link pointed. Back to
		// editing is exempt (data-dirty-exempt): the editor loads the copy.
		class unsaved_preview_screen final: public Wt::WContainerWidget
		{
		public:
			unsaved_preview_screen(const render_context& ctx, subject_maker make, long long id):
			  m_ctx{ctx}, m_subject{make(m_ctx, id)}
			{
				setStyleClass("draft-preview unsaved-preview");

				m_bar = addNew<Wt::WContainerWidget>();
				m_bar->setId("unsaved-bar");
				m_bar->setStyleClass("preview-note unsaved-bar");
				// Where focus goes when the control that opened a popup is
				// rebuilt away (Save draft and Publish… are, by a save).
				m_bar->setAttributeValue("tabindex", "-1");
				m_heading = m_bar->addNew<Wt::WContainerWidget>();
				m_status.attach(m_bar, "unsaved-preview-summary");
				m_status.live()->setId("unsaved-preview-live");

				m_body = addNew<Wt::WContainerWidget>();
				// Built here, never in an Ajax update.
				auto* const dialog = addNew<ui::modal_dialog>("editor-dialog", "Confirm");
				const auto  noun   = m_subject->noun();
				m_frame            = std::make_unique<draft_editor_frame>(this, std::string{preview_form_id},
				                                                         frame_words{.kind_noun    = noun,
				                                                                     .this_heading = "This " + noun,
				                                                                     .delete_label = "Delete " + noun + "…",
				                                                                     .publish_id   = "unsaved-publish",
				                                                                     .this_id      = "this-" + noun},
				                                                         *dialog, m_ctx);
				// Without JavaScript Publish's question is asked here, in the
				// bar, where the page load after the press puts the reader.
				m_frame->add_confirm_host(m_bar);
				m_frame->set_focus_target(m_bar);
				m_actions = m_bar->addNew<Wt::WContainerWidget>();
				m_actions->setStyleClass("admin-actions unsaved-bar-actions");

				ui::keep_dirty(this, leave_function);
				m_leave.connect(this, &unsaved_preview_screen::leave);
				define_leave();

				auto copy = m_ctx.drafts.find_unsaved(m_ctx.session.user_id, m_subject->kind(), m_subject->id());
				if(!copy.has_value())
				{
					show(shown::none);
					return;
				}
				if(!m_subject->readable(copy->payload))
				{
					m_unreadable_at = copy->saved_at;
					show(shown::unreadable);
					return;
				}
				m_copy = std::move(copy);
				show(shown::copy);
			}

		protected:
			// A page load's upgrade: window.ntrUnsavedLeave sent while the
			// page was plain HTML never ran.
			void enableAjax() override
			{
				Wt::WContainerWidget::enableAjax();
				define_leave();
			}

		private:
			enum class shown
			{
				copy,
				none,
				unreadable,
				saved,
			};

			void define_leave()
			{
				if(auto* const app = Wt::WApplication::instance(); app != nullptr)
				{
					app->doJavaScript("window." + std::string{leave_function} + "=function(h){" +
					                  m_leave.createCall({"h"}) + "};");
				}
			}

			bool publisher() const { return publish_refusal(m_ctx.session, {}).empty(); }

			void show(shown what)
			{
				m_heading->clear();
				m_actions->clear();
				m_body->clear();
				// Dirty while a copy is shown: a link off the page asks first.
				ui::render_dirty(this, what == shown::copy);

				if(what != shown::copy)
				{
					if(what == shown::none)
					{
						ui::add_paragraph(m_heading, no_copy_words, "unsaved-bar-text")->setId("unsaved-bar-text");
					}
					else if(what == shown::unreadable)
					{
						const auto when =
						  ui::short_when(*m_unreadable_at, m_ctx.formats, attendance::team_zone().value_or(nullptr));
						ui::add_paragraph(m_heading,
						                  "Your unsaved changes from " + when +
						                    " could not be read, so this is what is saved. The editor can discard them.",
						                  "unsaved-bar-text")
						  ->setId("unsaved-bar-text");
					}
					// Saved: the live region says so.
					m_subject->draw_saved(m_body);
					return;
				}

				ui::add_heading(m_heading, "h2", unsaved_heading)->setId("unsaved-bar-heading");
				if(m_copy->photo_removed)
				{
					ui::add_paragraph(m_heading, "A photo in your unsaved changes was removed from the site.")
					  ->setId("unsaved-bar-photo");
				}

				// A page link, so it works without JavaScript; exempt from the
				// leave question, because the editor loads the copy again.
				auto* const back = m_actions->addNew<Wt::WAnchor>(ui::page_link(m_subject->editor()));
				back->setId("unsaved-back");
				ui::exempt_from_leave(back);
				ui::style_as_button(back, ui::button_kind::secondary);
				ui::add_text(back, "Back to editing");

				// The one action a drafter's preview is for; a coach's is Publish.
				auto* const save = ui::add_button(m_actions, "Save draft",
				                                  publisher() ? ui::button_kind::secondary : ui::button_kind::primary,
				                                  "unsaved-save");
				save->clicked().connect(this, &unsaved_preview_screen::save_now);
				if(publisher())
				{
					auto* const publish = ui::add_button(m_actions, "Publish…", ui::button_kind::primary, "unsaved-publish");
					publish->clicked().connect(this, &unsaved_preview_screen::start_publish);
				}
				m_subject->draw_copy(m_body, m_copy->payload);
			}

			// The sign-in, re-read at the press: signed out, the tab is
			// already on /members and nothing may follow.
			bool signed_in()
			{
				return refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) != actor_state::signed_out;
			}

			// Save draft of the copy shown: the editor's checks, its base
			// version, and on success the copy shown (only that one) gone.
			bool write_copy(const std::string& lead, const std::string& failed, const std::string& verb)
			{
				if(!m_copy.has_value())
				{
					return false;
				}
				const auto kind = m_subject->kind();
				const auto id   = m_subject->id();
				if(gone(verb))
				{
					return false;
				}
				const auto draft    = m_ctx.drafts.find(kind, id);
				const auto prepared = m_subject->prepare(m_copy->payload, draft);
				if(prepared.refusal)
				{
					m_status.report(prepared.refusal.led(lead));
					return false;
				}
				// The working copy's one stale check (working-copy spec): the
				// item moved on since the copy was begun.
				if(const auto stale = stale_copy_refusal(m_ctx.drafts, *m_copy, m_subject->noun()); stale.has_value())
				{
					m_status.report(*stale);
					return false;
				}
				const auto based_on =
				  draft.has_value() ? draft->based_on_revision : m_ctx.revisions.latest_revision_id(kind, id).value_or(0);
				switch(m_ctx.drafts.save(kind, id, prepared.payload,
				                         draft.has_value() ? std::optional<int>{draft->version} : std::nullopt,
				                         m_ctx.session.user_id, based_on))
				{
				case draft_save::stale:
					m_status.report(stale_copy_sentence(m_subject->noun()));
					return false;
				case draft_save::failed:
					m_status.report(failed);
					return false;
				case draft_save::saved:
					break;
				}
				// A copy another tab of this person has stored since is kept.
				m_ctx.drafts.discard_unsaved(m_ctx.session.user_id, kind, id, m_copy->saved_at);
				m_copy.reset();
				show(shown::saved);
				m_frame->mark_clean();
				m_status.announce(saved_words);
				return true;
			}

			// Deleted since this screen was built (another administrator, or
			// another tab): said, with nothing left to press. True when gone.
			bool gone(const std::string& verb)
			{
				if(m_subject->exists())
				{
					return false;
				}
				m_actions->clear();
				m_status.report("This " + m_subject->noun() + " no longer exists, so nothing was " + verb + ".");
				return true;
			}

			void save_now()
			{
				if(!signed_in())
				{
					return;
				}
				if(const auto refusal = draft_write_refusal(m_ctx.session, "saved"); !refusal.empty())
				{
					m_status.report(refusal);
					return;
				}
				write_copy("The draft was not saved", "The draft could not be saved. Try again in a moment.", "saved");
			}

			void start_publish()
			{
				if(!signed_in())
				{
					return;
				}
				if(const auto refusal = publish_refusal(m_ctx.session, "published"); !refusal.empty())
				{
					if(gone("published"))
					{
						return;
					}
					// The controls follow the rights the account holds now.
					show(m_copy.has_value() ? shown::copy : shown::saved);
					m_status.report(refusal);
					return;
				}
				// Save & publish: the copy goes into the draft first.
				if(!write_copy(m_subject->publish_lead(),
				               "The draft could not be saved, so nothing was published. Try again in a moment.",
				               "published"))
				{
					return;
				}
				const auto draft = m_ctx.drafts.find(m_subject->kind(), m_subject->id());
				if(!draft.has_value())
				{
					m_status.report("The draft was discarded since it was saved, so nothing was published.");
					return;
				}
				// What the question describes is what may be published: a
				// draft saved again before the confirm is refused.
				const int  version = draft->version;
				const auto preview = m_subject->describe();
				m_frame->ask({.title         = "Publish " + m_subject->noun(),
				              .question      = m_subject->publish_question(),
				              .confirm_label = "Publish",
				              .confirm_id    = "publish-confirm",
				              .action        = [this, version] { publish_now(version); },
				              .confirm_kind  = ui::button_kind::primary,
				              .details = [preview](Wt::WContainerWidget* host) { add_publish_details(host, preview); }});
			}

			void publish_now(int version)
			{
				if(!signed_in() || gone("published"))
				{
					return;
				}
				const auto before = m_subject->address();
				const auto result = m_subject->publish(version);
				switch(result.outcome)
				{
				case publish_outcome::published:
				case publish_outcome::albums_failed:
				{
					show(shown::saved);
					m_subject->published();
					// A page published under a new slug: the address follows,
					// without re-dispatching this screen.
					if(const auto after = m_subject->address(); after != before)
					{
						if(auto* const app = Wt::WApplication::instance(); app != nullptr)
						{
							app->setInternalPath(after, false);
						}
					}
					if(result.outcome == publish_outcome::published)
					{
						m_status.announce(result.message);
					}
					else
					{
						m_status.report(result.message);
					}
					return;
				}
				case publish_outcome::refused:
				case publish_outcome::media_failed:
				case publish_outcome::content_failed:
					m_status.report(result.message);
					return;
				}
			}

			// A link off the page, its leave confirmed in the browser: the copy
			// shown goes (only that one), then the browser goes where the link
			// pointed. Anything but a web address is not a link's.
			void leave(const std::string& href)
			{
				if(!may_leave_for(href))
				{
					// The browser cleared its marks when the leave was
					// confirmed: put them back, so the next link still asks
					// rather than leaving the copy behind unasked.
					if(m_copy.has_value())
					{
						m_frame->mark_dirty();
					}
					return;
				}
				if(!signed_in())
				{
					return;
				}
				if(m_copy.has_value())
				{
					m_ctx.drafts.discard_unsaved(m_ctx.session.user_id, m_subject->kind(), m_subject->id(),
					                             m_copy->saved_at);
					m_copy.reset();
				}
				if(auto* const app = Wt::WApplication::instance(); app != nullptr)
				{
					app->redirect(href);
				}
			}

			// A web address on this site: its host is the site's configured
			// one, or the one this browser is using (a server reached under
			// another name, as a test server is, links to itself by it).
			bool may_leave_for(const std::string& href) const
			{
				// Never a space or a control byte (a line break would reach
				// the redirect's header as written), whatever trims or reads
				// past it below.
				if(links::has_control_or_space(href))
				{
					return false;
				}
				// A web address whose host reads, never one links:: cannot
				// parse (which is_external would count as this site's own).
				if(!links::is_web_address(href))
				{
					return false;
				}
				if(!links::is_external(href, m_ctx.site_url))
				{
					return true;
				}
				auto* const app = Wt::WApplication::instance();
				return app != nullptr && !links::is_external(href, app->makeAbsoluteUrl(app->bookmarkUrl("/")));
			}

		public:
			// The leave signal's handler, for tests (testing::press_unsaved_leave).
			void leave_for_test(const std::string& href) { m_leave.emit(href); }

		private:
			// A COPY of the context: the handlers fire long after the render
			// that built this screen has returned.
			render_context                      m_ctx;
			std::unique_ptr<copy_subject>       m_subject;
			std::optional<unsaved_copy>         m_copy;
			std::optional<Wt::WDateTime>        m_unreadable_at;
			Wt::WContainerWidget*               m_bar{nullptr};
			Wt::WContainerWidget*               m_heading{nullptr};
			Wt::WContainerWidget*               m_actions{nullptr};
			Wt::WContainerWidget*               m_body{nullptr};
			status_region                       m_status;
			std::unique_ptr<draft_editor_frame> m_frame;
			Wt::JSignal<std::string>            m_leave{this, "unsavedLeave"};
		};

		std::unique_ptr<copy_subject> make_page_copy(const render_context& ctx, long long id)
		{
			return std::make_unique<page_copy>(ctx, id);
		}

		template<typename Entry>
		std::unique_ptr<copy_subject> make_item_copy(const render_context& ctx, long long id)
		{
			return std::make_unique<item_copy<Entry>>(ctx, id);
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_unsaved_preview(const std::string& slug, const render_context& ctx)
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
		return std::make_unique<unsaved_preview_screen>(ctx, make_page_copy, live->id);
	}

	std::unique_ptr<Wt::WWidget> make_unsaved_preview(entity_kind kind, long long id, const render_context& ctx)
	{
		if(!may_preview(ctx.session))
		{
			return nullptr;
		}
		switch(kind)
		{
		case entity_kind::robot:
			return ctx.content.find_robot_by_id(id).has_value()
			         ? std::make_unique<unsaved_preview_screen>(ctx, make_item_copy<robot_entry>, id)
			         : nullptr;
		case entity_kind::sponsor:
			return ctx.content.find_sponsor_by_id(id).has_value()
			         ? std::make_unique<unsaved_preview_screen>(ctx, make_item_copy<sponsor_entry>, id)
			         : nullptr;
		case entity_kind::event:
			return ctx.content.find_event_by_id(id).has_value()
			         ? std::make_unique<unsaved_preview_screen>(ctx, make_item_copy<event_entry>, id)
			         : nullptr;
		default:
			// A page is named by its slug (the overload above).
			return nullptr;
		}
	}
	namespace testing
	{
		void press_unsaved_leave(Wt::WWidget& screen, const std::string& href)
		{
			if(auto* const preview = dynamic_cast<unsaved_preview_screen*>(&screen); preview != nullptr)
			{
				preview->leave_for_test(href);
			}
		}
	} // namespace testing
} // namespace admin
