#include "page_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WComboBox.h>
#include <Wt/WImage.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <algorithm>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_publish.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "attendance/team_clock.hpp"
#include "auth/user_db.hpp"
#include "content/section_types.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/form_field.hpp"
#include "media/media_store.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	std::string editor_path(const std::string& slug)
	{
		return std::format("{}/{}", path_for(screen::pages), slug);
	}

	std::string preview_path(const std::string& slug)
	{
		return editor_path(slug) + "/preview";
	}

	namespace
	{
		// The id of the editor's form: what form_dirty.js marks dirty and
		// what every control it relabels names (data-dirty-for).
		constexpr const char* form_id = "page-editor-form";

		// Words, never a colour (WCAG 1.4.1): a pill is its text on a fill,
		// and the fill only repeats what the text says.
		void add_pill(Wt::WContainerWidget* parent, std::string_view words, std::string_view modifier)
		{
			ui::add_text(parent, words, "state-pill state-pill-" + std::string{modifier});
		}

		void add_state_pill(Wt::WContainerWidget* parent, bool live)
		{
			add_pill(parent, live ? "Live" : "Not on site", live ? "live" : "off");
		}

		// Index into content::section_types for a stored type id, or npos.
		//
		// Deliberately NOT falling back to index 0. An earlier version did, and
		// because the picker's index is what save() writes back, editing a page
		// for any reason at all silently rewrote every unrecognised section to
		// "hero" — the coach need never have touched that section. See
		// build_sections() for what an unrecognised type gets instead.
		std::size_t type_index(const std::string& id)
		{
			for(std::size_t i = 0; i < content::section_types.size(); ++i)
			{
				if(content::section_types[i].id == id)
				{
					return i;
				}
			}
			return std::string::npos;
		}

		// A section's DOM id prefix, and the spelling of its place in a
		// draft's placements: "section-<id>" for a live section, and
		// "section-new-<n>" for one a draft added (id -n), which has no row
		// until the draft is published.
		std::string section_prefix(long long id)
		{
			return id < 0 ? "section-new-" + std::to_string(-id) : "section-" + std::to_string(id);
		}

		std::string placement_where(long long id)
		{
			return id < 0 ? "section:new-" + std::to_string(-id) : "section:" + std::to_string(id);
		}

		// Whether this session may draft: hold draft_content, or
		// administer_site, which holds everything a drafter can.
		bool may_draft(const auth::session_data& session)
		{
			return draft_write_refusal(session, {}).empty();
		}

		// ── The pages list ────────────────────────────────────────────────────

		class page_list_screen: public admin_shell
		{
		public:
			explicit page_list_screen(const render_context& ctx);

		private:
			void build();
			void create_page();

			// References, never the render_context itself: that struct is built
			// on the stack by the page controller and lives only for the
			// duration of the render, while these handlers fire long after it
			// has gone. The databases outlive the application session.
			content_db&           m_content;
			draft_db&             m_drafts;
			revision_db&          m_revisions;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		page_list_screen::page_list_screen(const render_context& ctx):
		  admin_shell{screen::pages, "Pages"},
		  m_content{ctx.content},
		  m_drafts{ctx.drafts},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out}
		{
			// Outside m_body on purpose: build() clears m_body, and a message
			// about what just happened must survive the rebuild that happened
			// because of it.
			attach_status("page-list-summary", /*with_live_region=*/false);
			m_body    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void page_list_screen::create_page()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// A drafter may start a page (drafts spec §2): it is Not on site
			// until a coach publishes it.
			if(const auto refusal = draft_write_refusal(m_session, "created"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			page_entry created;
			{
				// Under the write lock from the read of every slug to the
				// insert, so two presses at once cannot both pick "new-page".
				content_db::transaction_scope scope{m_content};
				const auto                    existing = m_content.load_pages(false);

				std::set<std::string> taken;
				int                   highest_order = 0;
				for(const auto& page: existing)
				{
					taken.insert(page.slug);
					highest_order = std::max(highest_order, page.nav_order);
				}

				// A generated slug still goes through the reserved list. "new-page"
				// is not reserved today, but nothing here should depend on that
				// staying true when someone mounts a new resource prefix.
				const auto reserved = paths::reserved_slugs();

				std::string slug   = "new-page";
				int         suffix = 1;
				while(taken.contains(slug) || reserved.contains(slug))
				{
					++suffix;
					slug = "new-page-" + std::to_string(suffix);
				}

				created.slug      = slug;
				created.title     = "Untitled page";
				created.nav_label = "Untitled";
				created.nav_order = highest_order + 1;
				// Not on site, always. A page that appears on the live site the
				// instant someone presses "New page" publishes an empty page to
				// the public.
				created.published = false;
				created.id        = m_content.add_page(created);
				scope.commit();
			}

			// With an empty draft (drafts spec §2): whatever is typed next is
			// the draft's, and the first Publish puts the page live.
			draft_payload payload;
			payload.snapshot_json = to_json(page_snapshot{created, {}});
			m_drafts.save(entity_kind::page, created.id, payload, std::nullopt, m_session.user_id,
			              m_revisions.latest_revision_id(entity_kind::page, created.id).value_or(0));

			report("Created a page that is not on the site yet. Give it a title and a slug.");

			// Straight into the editor: the point of the control is to start
			// editing, and a person left on the list has to find the row they
			// just made.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(editor_path(created.slug), true);
				return;
			}
			build();
		}

		void page_list_screen::build()
		{
			m_body->clear();

			auto* const intro = m_body->addNew<Wt::WText>();
			intro->setHtmlTagName("p");
			intro->setInline(false);
			set_plain_text(intro,
			               "Every page on the site. A page that is not on the site, and every draft, is seen only by "
			               "the people who edit the site.");

			auto* const create = ui::add_button(m_body, "New page", ui::button_kind::primary, "new-page");
			create->clicked().connect([this] { create_page(); });

			auto* const rows = ui::add_scrolling_table(m_body, "All pages", {"Slug", "Title", "Navigation order", "State"});

			std::set<long long> drafted;
			for(const auto& draft: m_drafts.all())
			{
				if(draft.kind == entity_kind::page)
				{
					drafted.insert(draft.entity_id);
				}
			}

			for(const auto& page: m_content.load_pages(false))
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const slug_cell = row->addNew<Wt::WContainerWidget>();
				slug_cell->setHtmlTagName("td");

				auto* const link =
				  slug_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(page.slug)));
				// Format before text: a slug is derived from person-typed text.
				set_plain_text(link, page.slug);
				// Every row's link would otherwise be named by its slug alone,
				// which says nothing about what following it does. The visible
				// text stays inside the accessible name, as WCAG 2.5.3 requires.
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + page.slug));

				add_cell(row, page.title, "page-row-title");
				add_cell(row, std::to_string(page.nav_order), "page-row-order");

				auto* const state = row->addNew<Wt::WContainerWidget>();
				state->setHtmlTagName("td");
				state->setStyleClass("page-row-state");
				add_state_pill(state, page.published);
				if(drafted.contains(page.id))
				{
					add_pill(state, "Draft", "draft");
				}
			}
		}

		// ── One page's editor ─────────────────────────────────────────────────
		//
		// Drafts spec §3 and §7. The editor never writes the live page: Save
		// draft, Add section and Delete section all write the page's one
		// draft row (draft_db), and the live page changes only at Publish.
		// What the form shows is the draft when there is one, else the live
		// page; form_state() is that overlaid with whatever has been typed.

		class page_editor_screen: public admin_shell
		{
		public:
			page_editor_screen(const page_entry& page, const render_context& ctx);

			// The live page overlaid with the draft's structure and the
			// form's values: what Save draft writes and Publish publishes.
			// Sections in ordinal order, renumbered 1..n; a section the draft
			// added keeps its negative id.
			page_snapshot form_state() const;

		private:
			// One section's controls. The three content fields are present only
			// when content::uses_field() says this type edits them, so a
			// null control means "this type has no such field" rather than "the
			// field is empty".
			struct section_form
			{
				long long id{0};
				// False when the stored type is not in the registry. The picker
				// then carries an extra "keep it" entry at index 0, and
				// form_state() shifts by one and keeps the type when that entry
				// is still selected.
				bool       type_known{true};
				form_field ordinal;
				form_field type;
				form_field heading;
				form_field body;
				form_field asset_key;
				// An image section's placement fields (drafts spec §4), plain
				// form fields so they work without JavaScript: shown while the
				// key is a tray photo or this section has a placement for it,
				// and read for the key they were shown for (`place_key`) only.
				Wt::WContainerWidget* place_box{nullptr};
				form_field            place_alt;
				form_field            place_credit;
				std::string           place_key;
			};

			// A question asked before a destructive press acts: in the
			// screen's popup with JavaScript, in a box at the top of the form
			// without (the same ids either way).
			struct confirmation
			{
				std::string           title;
				std::string           question;
				std::string           confirm_label;
				std::string           confirm_id;
				std::function<void()> action;
				// Destructive for a delete, discard or unpublish; primary for
				// Publish, the one action the screen is for.
				ui::button_kind       confirm_kind{ui::button_kind::destructive};
				// What else the question shows, between it and its buttons
				// (Publish's summary and lists).
				std::function<void(Wt::WContainerWidget*)> details{};
			};

			enum class write_result
			{
				saved,
				stale,
				failed,
			};

			void load();
			void build();
			void build_title();
			void build_banner(Wt::WContainerWidget* parent);
			void build_page_fields(Wt::WContainerWidget* parent);
			void build_sections(Wt::WContainerWidget* parent);
			void build_bar(Wt::WContainerWidget* parent);
			void build_this_page(Wt::WContainerWidget* parent);

			// A gallery section's album (drafts spec §5): its photos as this
			// draft has them, from a fresh manifest read for whatever the
			// album field names now, with what the draft adds and removes
			// marked; Add image to this album and each photo's Remove from
			// this album, which write the draft, never the image list. Only
			// Publish changes the album on the site.
			void build_album(Wt::WContainerWidget* block, const std::string& prefix, Wt::WFormWidget* album_field,
			                 int ordinal);
			void render_album_photos(Wt::WContainerWidget* list, const std::string& prefix, const std::string& album);
			void open_album_picker(Wt::WFormWidget* album_field, const std::string& prefix);
			// The album step's Done: the add (or the undoing of a removal)
			// and its placement, written to the draft with what is typed.
			// False, said in the popup, when refused.
			bool add_to_album(const std::string& album, const placement& made,
			                  const std::function<void(const std::string&)>& refuse);
			// Without JavaScript, the same add from plain fields under the
			// album's list: a key, its alt text as used here, credit and
			// caption.
			void build_album_form(Wt::WContainerWidget* host, const std::string& prefix, Wt::WFormWidget* album_field,
			                      bool coach);
			void submit_album_form(const std::string& prefix, Wt::WFormWidget* album_field);
			void remove_from_album(const std::string& album, const std::string& key, const std::string& prefix);
			std::vector<album_change> saved_album_changes() const;

			void save_draft();
			void add_section();
			void remove_section(long long section_id);
			// Discards the draft only while it is still `version`.
			void discard_draft(int version);
			void remove_page();

			// Publish… (and Save & publish…): saves what is typed first, then
			// asks with the summary and the lists; publish_now runs it.
			void start_publish();
			void publish_now(std::optional<int> draft_version);
			void unpublish_now();
			// The editor's re-check for a publish-rights press: false (and
			// the reason reported) when it may not go ahead.
			bool may_publish(const std::string& verb);
			void add_publish_details(Wt::WContainerWidget* host, const publish_preview& preview);
			void nav_changed();

			// The press's re-check for a draft write: false (and the reason
			// reported) when it may not go ahead.
			bool may_write_draft(const std::string& verb);
			bool valid_page_fields(const page_snapshot& state);
			// The placements a write of `state` carries (drafts spec §4): the
			// album ones, and each section's only while that section is in
			// `state` showing the key it was written for.
			std::vector<placement> placements_for(const page_snapshot& state) const;
			// Save draft's and Save & publish's check of the image fields:
			// a photo from the tray needs its alt text, and a drafter may put
			// in a field only a key drafter_visible_keys names (one the live
			// section already shows stays). False, with the fields marked and
			// the reason reported, when it may not go ahead.
			//
			// Add section and Delete section ask only the key question
			// (`keys_only`): they write the draft too, and a key a drafter may
			// not use, saved by one of them, would come back as one "the saved
			// draft already holds". A tray photo's alt text is Save draft's
			// question, asked where its words are written. `refused` leads the
			// report ("The draft was not saved: ").
			enum class image_check
			{
				all,
				keys_only,
			};
			bool valid_images(const page_snapshot& state, image_check check = image_check::all,
			                  const std::string& refused = "The draft was not saved: ");
			// The placement fields under section `id`'s key: shown for `key`
			// with `with`'s words (empty without one), or hidden.
			void show_placement_fields(long long id, const std::string& key, const placement* with);
			void hide_placement_fields(long long id);
			// After the key field changes: the fields follow the key.
			void key_changed(long long id);
			section_form* section_form_for(long long id);
			// `album_changes`: the draft's own, unless given.
			write_result write_draft(const page_snapshot& state, std::vector<placement> placements,
			                         std::optional<std::vector<album_change>> album_changes = std::nullopt);
			void report_stale();

			void ask(confirmation question);
			void fill_confirmation(Wt::WContainerWidget* host, bool in_popup);

			// form_dirty.js: the form is clean after a save, and dirty after a
			// change the browser did not type (a picked image).
			void mark_clean();
			void mark_dirty();

			// See page_list_screen: references to the stores, never to the
			// render_context, which is a stack temporary.
			content_db&           m_content;
			revision_db&          m_revisions;
			draft_db&             m_drafts;
			auth::user_db&        m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. The delete handlers need it because a
			// press by an account that has since been REMOVED must end the
			// session rather than merely refuse — see revocation.hpp.
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_page_id{0};

			// What load() read: the live page, its draft, and what the form
			// starts from (the draft's snapshot, or the live page).
			std::optional<page_entry>  m_live;
			std::optional<draft_entry> m_draft;
			page_snapshot              m_base;
			bool                       m_draft_unreadable{false};
			// The draft's placements, and any made in the picker since it was
			// loaded: what the next write carries (placements_for).
			std::vector<placement>     m_placements;
			// True between a Save draft and the next rebuild from elsewhere:
			// Save draft's clean label is then "Saved ✓".
			bool                       m_just_saved{false};
			// True right after a Publish: Publish's clean label is then a
			// disabled "Published ✓" until the next change.
			bool                       m_just_published{false};

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_title_pills{nullptr};
			Wt::WContainerWidget* m_body{nullptr};
			Wt::WContainerWidget* m_confirm_host{nullptr};

			form_field                m_slug;
			form_field                m_title;
			form_field                m_nav_label;
			form_field                m_meta_description;
			form_field                m_nav_order;
			std::vector<section_form> m_sections;

			Wt::WPushButton* m_save{nullptr};
			// Publish… (publish rights only).
			Wt::WPushButton* m_publish{nullptr};

			// A COPY of the context, for media_editor_screen's m_ctx reason:
			// the image picker's handlers fire long after the render that
			// built this screen has returned.
			render_context            m_ctx;
			// One picker for every image-key field here, and one popup for
			// this screen's confirmations, both outside m_body, which build()
			// clears, and both built here, never in an Ajax update.
			ui::modal_dialog*         m_picker{nullptr};
			ui::modal_dialog*         m_dialog{nullptr};
			std::optional<confirmation> m_confirm;
		};

		page_editor_screen::page_editor_screen(const page_entry& page, const render_context& ctx):
		  admin_shell{screen::pages, "Edit page"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_drafts{ctx.drafts},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_page_id{page.id},
		  m_ctx{ctx}
		{
			// The <h1> is the shell's and says only "Edit page"; this says which
			// page, with its Live / Not on site pill beside it. A title is
			// person-typed text, so it goes through the plain-format-first
			// path; build() fills both.
			auto* const title_row = body()->addNew<Wt::WContainerWidget>();
			title_row->setStyleClass("editor-title-row");
			m_title_text = title_row->addNew<Wt::WText>();
			m_title_text->setHtmlTagName("h2");
			m_title_text->setInline(false);
			m_title_text->setStyleClass("admin-entity-title");
			m_title_text->setId("page-editor-title");
			m_title_pills = title_row->addNew<Wt::WContainerWidget>();
			m_title_pills->setStyleClass("editor-title-pills");

			// Both live outside m_body, which build() clears: a message about
			// what just happened must survive the rebuild it triggered.
			attach_status("page-editor-summary");
			status().live()->setId("page-editor-live");

			m_body = body()->addNew<Wt::WContainerWidget>();
			// The form form_dirty.js watches: typing anywhere inside marks it
			// dirty, and the bar's controls follow the mark.
			m_body->setId(form_id);
			m_body->setStyleClass("page-editor-form");
			m_body->setAttributeValue("data-dirty-form", "1");
			m_picker = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			m_dialog = body()->addNew<ui::modal_dialog>("editor-dialog", "Confirm");
			m_dialog->closed().connect([this] { m_confirm.reset(); });
			load();
			build();
		}

		void page_editor_screen::load()
		{
			m_live  = m_content.find_page_by_id(m_page_id);
			m_draft = m_drafts.find(entity_kind::page, m_page_id);
			m_draft_unreadable = false;
			m_placements       = m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{};
			if(!m_live.has_value())
			{
				return;
			}

			std::optional<page_snapshot> parsed;
			if(m_draft.has_value())
			{
				parsed = page_from_json(m_draft->payload.snapshot_json);
				m_draft_unreadable = !parsed.has_value();
			}
			m_base = parsed.value_or(page_snapshot{*m_live, m_content.load_sections(m_page_id)});
			// The live row's identity and state, whatever the draft says:
			// neither is the draft's to change.
			m_base.page.id        = m_live->id;
			m_base.page.published = m_live->published;
			for(auto& section: m_base.sections)
			{
				section.page_id = m_page_id;
			}
		}

		page_snapshot page_editor_screen::form_state() const
		{
			page_snapshot state = m_base;
			if(m_slug.control == nullptr)
			{
				return state;
			}
			state.page.slug             = trim(m_slug.control->valueText().toUTF8());
			state.page.title            = trim(m_title.control->valueText().toUTF8());
			state.page.nav_label        = trim(m_nav_label.control->valueText().toUTF8());
			state.page.meta_description = m_meta_description.control->valueText().toUTF8();
			state.page.nav_order        = parse_int(m_nav_order.control->valueText().toUTF8(), m_base.page.nav_order);

			// From the form's sections, each over the base section with its
			// id: a field this type does not edit keeps whatever it held. The
			// control is absent, so there is no value to read, and blanking it
			// would throw away a heading the moment someone flipped a section
			// to a type without one and back again.
			std::vector<section_entry> sections;
			for(const auto& fields: m_sections)
			{
				const auto found = std::ranges::find(m_base.sections, fields.id, &section_entry::id);
				section_entry entry = found != m_base.sections.end() ? *found : section_entry{};
				entry.id            = fields.id;
				// The editor knows which page it is editing. Never the form.
				entry.page_id = m_page_id;
				entry.ordinal = parse_int(fields.ordinal.control->valueText().toUTF8(), entry.ordinal);

				// An unrecognised type's picker carries its own "keep it" entry
				// at index 0, so a registry index here is one lower. Leaving the
				// selection there keeps the type — which is the whole point: a
				// page edited for an unrelated reason must not silently rewrite
				// a section this build happens not to recognise.
				const auto index  = dynamic_cast<const Wt::WComboBox*>(fields.type.control)->currentIndex();
				const auto chosen = fields.type_known ? index : index - 1;
				if(chosen >= 0 && static_cast<std::size_t>(chosen) < content::section_types.size())
				{
					entry.type = std::string{content::section_types.at(static_cast<std::size_t>(chosen)).id};
				}
				if(fields.heading.control != nullptr)
				{
					entry.heading = fields.heading.control->valueText().toUTF8();
				}
				if(fields.body.control != nullptr)
				{
					entry.body = fields.body.control->valueText().toUTF8();
				}
				if(fields.asset_key.control != nullptr)
				{
					entry.asset_key = trim(fields.asset_key.control->valueText().toUTF8());
				}
				sections.push_back(std::move(entry));
			}
			// Ordinals are typed by hand, so they leave gaps and ties behind.
			// Renumbering to 1..n keeps the next round's arithmetic
			// predictable, as the live save always did.
			std::ranges::stable_sort(sections, {}, &section_entry::ordinal);
			int ordinal = 0;
			for(auto& section: sections)
			{
				section.ordinal = ++ordinal;
			}
			state.sections = std::move(sections);
			return state;
		}

		void page_editor_screen::build()
		{
			m_body->clear();
			m_sections.clear();
			m_slug             = {};
			m_title            = {};
			m_nav_label        = {};
			m_meta_description = {};
			m_nav_order        = {};
			m_save             = nullptr;
			m_publish          = nullptr;
			m_confirm_host     = nullptr;
			m_title_pills->clear();

			if(!m_live.has_value())
			{
				// Deleted underneath this editor, by another coach or by this
				// one in another tab. Saying so beats a form whose every write
				// silently fails.
				set_plain_text(m_title_text, "");
				add_paragraph(m_body, "This page no longer exists.");
				return;
			}

			build_title();
			build_banner(m_body);
			// Without JavaScript a confirmation is part of the page, here at
			// the top, where a page load puts the reader.
			m_confirm_host = m_body->addNew<Wt::WContainerWidget>();
			m_confirm_host->setId("editor-confirm-host");
			build_page_fields(m_body);
			build_sections(m_body);
			build_bar(m_body);
			build_this_page(m_body);
		}

		void page_editor_screen::build_title()
		{
			set_plain_text(m_title_text, m_base.page.title);
			add_state_pill(m_title_pills, m_live->published);
			if(m_draft.has_value())
			{
				add_pill(m_title_pills, "Draft", "draft");
			}
		}

		void page_editor_screen::build_banner(Wt::WContainerWidget* parent)
		{
			if(!m_draft.has_value())
			{
				return;
			}
			auto* const banner = parent->addNew<Wt::WContainerWidget>();
			banner->setId("draft-banner");
			banner->setStyleClass("editor-draft-banner");
			banner->setAttributeValue("role", "status");

			std::string words;
			if(m_draft_unreadable)
			{
				words = "The saved draft could not be read, so this shows the live page. Save draft replaces it.";
			}
			else
			{
				const auto who  = m_draft->saved_by == m_session.user_id ? std::string{"you"}
				                                                         : auth::display_name_for(m_users, m_draft->saved_by);
				const auto when = ui::short_when(m_draft->saved_at, m_ctx.formats, attendance::team_zone().value_or(nullptr));
				words           = "Draft — " + who + " saved this " + when + ". " +
				        (m_live->published ? "The live page has not changed." : "This page is not on the site yet.");
			}
			ui::add_text(banner, words, "editor-draft-banner-text")->setId("draft-banner-text");

			// A History revert (or any other recorded change to the live page)
			// since the draft was started: the draft still holds the page as
			// it was then, and its Publish replaces the current page (drafts
			// spec §3). Neutral wording, because a revert is only one way here.
			if(!m_draft_unreadable &&
			   m_revisions.latest_revision_id(entity_kind::page, m_page_id).value_or(0) != m_draft->based_on_revision)
			{
				ui::add_text(banner,
				             "The page has changed since this draft was started. Publishing the draft replaces the "
				             "current page.",
				             "editor-draft-banner-text")
				  ->setId("draft-banner-older");
			}

			auto* const preview = banner->addNew<Wt::WAnchor>(ui::page_link(preview_path(m_live->slug)));
			preview->setId("draft-banner-preview");
			ui::add_text(preview, "Preview the draft");
		}

		void page_editor_screen::build_page_fields(Wt::WContainerWidget* parent)
		{
			const auto& page = m_base.page;

			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-details");
			add_heading(group, "h3", "Page details");

			auto* const form = group->addNew<Wt::WContainerWidget>();
			// Deliberately a <div>, not a <form>. Wt's progressive-bootstrap
			// fallback already wraps the page body in an auto-generated
			// <form id="Wt-form">, and HTML5 forbids nesting one inside
			// another — browsers drop the inner start tag while parsing, which
			// desyncs the DOM from the one Wt's bootstrap script assumes it
			// built. See widgets/contact_form_section.cpp for the full account.
			form->setStyleClass("admin-form page-fields");

			m_slug  = add_form_field(form, "page-slug", "Slug", std::make_unique<Wt::WLineEdit>(), true);
			m_title = add_form_field(form, "page-title", "Title", std::make_unique<Wt::WLineEdit>(), true);
			m_nav_label =
			  add_form_field(form, "page-nav-label", "Navigation label", std::make_unique<Wt::WLineEdit>(), false);
			m_meta_description =
			  add_form_field(form, "page-meta-description", "Meta description", std::make_unique<Wt::WTextArea>(), false);
			m_nav_order =
			  add_form_field(form, "page-nav-order", "Navigation order", std::make_unique<Wt::WLineEdit>(), false);
			// type=number is a native input attribute, so the field still
			// constrains input with JavaScript off; nothing here depends on a
			// script to validate it.
			m_nav_order.control->setAttributeValue("type", "number");
			// No Published checkbox (drafts spec §7): publishing is the bar's
			// Publish…, and taking a page off the site is Unpublish… below.

			m_slug.control->setValueText(Wt::WString::fromUTF8(page.slug));
			m_title.control->setValueText(Wt::WString::fromUTF8(page.title));
			m_nav_label.control->setValueText(Wt::WString::fromUTF8(page.nav_label));
			m_meta_description.control->setValueText(Wt::WString::fromUTF8(page.meta_description));
			m_nav_order.control->setValueText(std::to_string(page.nav_order));
		}

		void page_editor_screen::build_sections(Wt::WContainerWidget* parent)
		{
			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-sections");
			add_heading(group, "h3", "Sections");

			const bool drafting = may_draft(m_session);
			// A drafter's view of a key: only what drafter_visible_keys names
			// gets its placement's words shown (a coach's draft may place a
			// staff photo here).
			const auto visible = may_edit_content(m_session) ? std::optional<std::set<std::string>>{}
			                                                 : std::optional{drafter_visible_keys(m_ctx)};

			for(const auto& section: m_base.sections)
			{
				const auto* const info  = content::find_section_type(section.type);
				const auto        known = type_index(section.type);

				// Keyed on the row id (or, for a section the draft added, its
				// draft-only id), not on the ordinal. The ordinal is what a
				// person types into the reorder field, so ordinal-keyed ids
				// move from one section to another on every reorder — which
				// would leave an e2e selector, or a <label for>, quietly
				// addressing a different section than the one it was written
				// against.
				const auto prefix = section_prefix(section.id);

				auto* const block = group->addNew<Wt::WContainerWidget>();
				block->setHtmlTagName("section");
				block->setStyleClass("admin-form section-block");

				auto* const block_heading = block->addNew<Wt::WText>();
				block_heading->setHtmlTagName("h4");
				block_heading->setInline(false);
				set_plain_text(block_heading,
				               "Section " + std::to_string(section.ordinal) + " — " +
				                 (info != nullptr ? std::string{info->label} : "type not recognized"));

				section_form fields;
				fields.id = section.id;

				fields.ordinal =
				  add_form_field(block, prefix + "-ordinal", "Order", std::make_unique<Wt::WLineEdit>(), false);
				fields.ordinal.control->setAttributeValue("type", "number");
				fields.ordinal.control->setValueText(std::to_string(section.ordinal));

				auto picker = std::make_unique<Wt::WComboBox>();
				if(info == nullptr)
				{
					// The picker's index is what form_state() writes back, so a
					// type this build does not know cannot simply be shown as
					// the first entry: editing the page title alone would then
					// rewrite the section to "hero", untouched and unasked.
					// This entry is index 0, is what the picker starts on, and
					// form_state() treats it as "leave the type alone".
					//
					// Reachable through ordinary use, not just registry churn:
					// seed_loader.cpp rejects only an EMPTY type and never
					// consults the registry, so a typo in content/*.json seeds
					// an unknown type — and tier-1 content seeds only once, so
					// correcting the JSON afterwards changes nothing.
					picker->addItem("Keep unrecognized type (" + section.type + ")");

					auto* const notice = block->addNew<Wt::WText>();
					notice->setHtmlTagName("p");
					notice->setInline(false);
					notice->setStyleClass("field-help section-unknown-type");
					set_plain_text(notice,
					               "This section's type, '" + section.type +
					                 "', is not one this site can render, so the section shows nothing on the page. "
					                 "Its type is left alone unless you choose a different one below.");
				}

				// Straight off the registry, so a type added there is
				// selectable here without touching this file.
				for(const auto& option: content::section_types)
				{
					picker->addItem(std::string{option.label});
				}
				picker->setCurrentIndex(info != nullptr ? static_cast<int>(known) : 0);
				fields.type       = add_form_field(block, prefix + "-type", "Type", std::move(picker), true);
				fields.type_known = info != nullptr;

				// Only the fields this type actually edits. A staff section
				// offered a body field invites a coach to type copy that
				// appears nowhere: staff renders from the media store and never
				// reads Section.body. An unrecognised type renders none of
				// them, and its stored values are left untouched.
				const auto& type_info = info != nullptr ? *info : content::section_types.front();

				if(info != nullptr && content::uses_field(type_info, content::section_field::heading))
				{
					fields.heading =
					  add_form_field(block, prefix + "-heading", "Heading", std::make_unique<Wt::WLineEdit>(), false);
					fields.heading.control->setValueText(Wt::WString::fromUTF8(section.heading));
				}

				if(info != nullptr && content::uses_field(type_info, content::section_field::body))
				{
					fields.body =
					  add_form_field(block, prefix + "-body", "Body", std::make_unique<Wt::WTextArea>(), false);
					fields.body.control->setValueText(Wt::WString::fromUTF8(section.body));
				}

				if(info != nullptr && content::uses_field(type_info, content::section_field::asset_key))
				{
					// The label comes from the registry, not from the column
					// name. `gallery` overloads asset_key to name an ALBUM.
					const auto asset_id = prefix + "-asset-key";
					fields.asset_key    = add_form_field(block,
					                                     asset_id,
					                                     std::string{type_info.asset_key_label},
					                                     std::make_unique<Wt::WLineEdit>(),
					                                     false);
					fields.asset_key.control->setValueText(Wt::WString::fromUTF8(section.asset_key));

					auto* const help = add_paragraph(block, std::string{type_info.asset_key_help}, "field-help");
					help->setId(asset_id + "-help");
					// add_form_field already pointed aria-describedby at the
					// error element; both ids have to be listed or naming the
					// help text silently unnames the error.
					fields.asset_key.control->setAttributeValue("aria-describedby",
					                                            asset_id + "-help " + asset_id + "-error");

					// Only where the key names an image: a gallery's is an
					// album name.
					if(content::section_asset_key_is_image(section.type))
					{
						// What is chosen is placed: its alt text as used
						// here, kept in the draft against this section.
						const auto where = placement_where(section.id);
						add_choose_image_button(
						  block, *m_picker, m_ctx, fields.asset_key,
						  "Image for section " + std::to_string(section.ordinal) + " of " +
						    m_title_text->text().toUTF8(),
						  [this](const std::string& message) { announce(message); },
						  placement_hook{.where   = where,
						                 .current = [this, where]() -> std::optional<placement>
						                 {
							                 const auto found = std::ranges::find(m_placements, where, &placement::where);
							                 return found != m_placements.end() ? std::optional{*found} : std::nullopt;
						                 },
						                 .placed = [this, id = section.id](const placement& made, const picker_review&)
						                 {
							                 std::erase_if(m_placements, [&made](const placement& p)
							                               { return p.where == made.where; });
							                 m_placements.push_back(made);
							                 show_placement_fields(id, made.key, &made);
							                 return true;
						                 }});

						// The same words as plain fields under the key, so a
						// photo from the tray can be described without
						// JavaScript too; the picker's step fills them.
						fields.place_box = block->addNew<Wt::WContainerWidget>();
						fields.place_box->setId(prefix + "-placement");
						fields.place_box->setStyleClass("placement-fields");
						fields.place_alt    = add_form_field(fields.place_box, prefix + "-alt", "Alt text, as used here",
						                                     std::make_unique<Wt::WLineEdit>(), false);
						fields.place_credit = add_form_field(fields.place_box, prefix + "-credit", "Credit",
						                                     std::make_unique<Wt::WLineEdit>(), false);
						fields.place_box->hide();
						const auto placed = std::ranges::find_if(m_placements, [&](const placement& p)
						                                         { return p.where == where && p.key == section.asset_key; });
						if(!section.asset_key.empty() && (!visible || visible->contains(section.asset_key)) &&
						   (placed != m_placements.end() || m_ctx.tray.find_by_key(section.asset_key).has_value()))
						{
							fields.place_key = section.asset_key;
							fields.place_box->show();
							if(placed != m_placements.end())
							{
								fields.place_alt.control->setValueText(Wt::WString::fromUTF8(placed->alt_text));
								fields.place_credit.control->setValueText(Wt::WString::fromUTF8(placed->credit));
							}
						}
						fields.asset_key.control->changed().connect(this, [this, id = section.id] { key_changed(id); });
						// A picked image changes the field on the server, which
						// the browser's own dirty marking never sees.
						fields.asset_key.control->changed().connect(this, [this] { mark_dirty(); });
					}

					// From the SAVED type, like every field here: a section
					// switched to gallery in the dropdown gets these once the
					// draft is saved and rebuilt, not before.
					if(info != nullptr && info->id == "gallery")
					{
						build_album(block, prefix, fields.asset_key.control, section.ordinal);
					}
				}

				if(drafting)
				{
					auto* const remove =
					  ui::add_button(block, "Delete section…", ui::button_kind::destructive, prefix + "-delete");
					// Every section's button would otherwise share one
					// accessible name.
					remove->setAttributeValue("aria-label", "Delete section " + std::to_string(section.ordinal) + "…");
					const auto target  = section.id;
					const auto ordinal = section.ordinal;
					remove->clicked().connect(
					  [this, target, ordinal, prefix]
					  {
						  ask({.title         = "Delete section " + std::to_string(ordinal),
						       .question      = "Delete section " + std::to_string(ordinal) +
						                   " from this draft? The live page keeps it until the draft is published.",
						       .confirm_label = "Delete section",
						       .confirm_id    = prefix + "-delete-confirm",
						       .action        = [this, target] { remove_section(target); }});
					  });
				}

				m_sections.push_back(fields);
			}

			auto* const add_block = group->addNew<Wt::WContainerWidget>();
			add_block->setStyleClass("admin-actions");
			auto* const add = ui::add_button(add_block, "Add section", ui::button_kind::secondary, "add-section");
			add->clicked().connect([this] { add_section(); });
		}

		void page_editor_screen::build_bar(Wt::WContainerWidget* parent)
		{
			// Fixed to the bottom of the viewport while the form is on screen
			// (_editor_bar.scss; the task page's save bar is the precedent):
			// the status on the left, the actions on the right.
			auto* const bar = parent->addNew<Wt::WContainerWidget>();
			bar->setId("editor-bar");
			bar->setStyleClass("editor-bar");

			// The status, and every label below, are the server's words for
			// a clean form; form_dirty.js swaps in the dirty ones while the
			// form holds unsaved typing. Without JavaScript the clean words
			// stay, Save draft is always enabled and Publish reads "Publish…".
			std::string clean_status = "No unsaved changes";
			const auto  zone         = attendance::team_zone().value_or(nullptr);
			if(m_just_saved && m_draft.has_value())
			{
				clean_status = "Saved by you, " + ui::short_when(m_draft->saved_at, m_ctx.formats, zone);
			}
			else if(m_just_published)
			{
				clean_status = "Published by you, " +
				               ui::short_when(Wt::WDateTime::currentDateTime(), m_ctx.formats, zone);
			}
			auto* const status = ui::add_text(bar, clean_status, "editor-bar-status");
			status->setId("editor-bar-status");
			status->setAttributeValue("data-dirty-for", form_id);
			status->setAttributeValue("data-dirty-label", "Unsaved changes");
			status->setAttributeValue("data-clean-label", Wt::WString::fromUTF8(clean_status));
			// Where focus goes when the button holding it is disabled.
			status->setAttributeValue("tabindex", "-1");

			auto* const actions = bar->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("editor-bar-actions");

			if(m_draft.has_value())
			{
				auto* const discard =
				  ui::add_button(actions, "Discard draft…", ui::button_kind::destructive, "discard-draft");
				discard->clicked().connect(
				  [this]
				  {
					  // What the question asks about is the draft as it is
					  // now: one saved again before the confirm is kept.
					  const int version = m_draft.has_value() ? m_draft->version : 0;
					  ask({.title         = "Discard draft",
					       .question      = "Discard this draft? The live page is not affected.",
					       .confirm_label = "Discard draft",
					       .confirm_id    = "discard-draft-confirm",
					       .action        = [this, version] { discard_draft(version); }});
				  });
			}

			// A page link: it opens in a new tab, bookmarked and without
			// JavaScript, and never carries this tab's session id.
			auto* const preview = actions->addNew<Wt::WAnchor>(ui::page_link(preview_path(m_live->slug)));
			preview->setId("preview-draft");
			ui::style_as_button(preview, ui::button_kind::secondary);
			ui::add_text(preview, "Preview");

			const bool publisher = publish_refusal(m_session, {}).empty();
			// The one action a drafter's screen is for; a coach's is Publish.
			m_save = ui::add_button(actions, "Save draft",
			                        publisher ? ui::button_kind::secondary : ui::button_kind::primary, "save-draft");
			m_save->setAttributeValue("data-dirty-for", form_id);
			m_save->setAttributeValue("data-dirty-label", "Save draft");
			m_save->setAttributeValue("data-clean-label", m_just_saved ? "Saved ✓" : "Save draft");
			m_save->setAttributeValue("data-clean-disabled", "1");
			m_save->setAttributeValue("data-dirty-focus", "editor-bar-status");
			m_save->clicked().connect([this] { save_draft(); });

			if(!publisher)
			{
				return;
			}
			// Publish's label says what it does (drafts spec §7): "Publish
			// draft…" with a draft, "Save & publish…" with unsaved typing,
			// a disabled "Published ✓" right after publishing, and a disabled
			// "Publish…" with nothing new. The server renders "Publish…"
			// enabled, which is what a browser without JavaScript keeps: the
			// press then saves anything typed before it asks.
			m_publish = ui::add_button(actions, "Publish…", ui::button_kind::primary, "publish-page");
			m_publish->addStyleClass("editor-bar-publish");
			m_publish->setAttributeValue("data-dirty-for", form_id);
			m_publish->setAttributeValue("data-dirty-label", "Save & publish…");
			m_publish->setAttributeValue("data-clean-label", m_just_published   ? "Published ✓"
			                                                 : m_draft.has_value() ? "Publish draft…"
			                                                                       : "Publish…");
			// A page not on the site, with no draft, can still be published as
			// it stands: that is how an Unpublish is undone.
			const bool publishable = m_draft.has_value() || !m_live->published;
			m_publish->setAttributeValue("data-clean-disabled", publishable && !m_just_published ? "0" : "1");
			m_publish->setAttributeValue("data-dirty-focus", "editor-bar-status");
			m_publish->clicked().connect([this] { start_publish(); });
		}

		void page_editor_screen::build_this_page(Wt::WContainerWidget* parent)
		{
			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-this-page");
			group->setId("this-page");
			add_heading(group, "h3", "This page");

			auto* const state = group->addNew<Wt::WContainerWidget>();
			state->setHtmlTagName("p");
			state->setStyleClass("editor-page-state");
			add_state_pill(state, m_live->published);
			ui::add_text(state, m_live->published ? "This page is live on the site." : "This page is not on the site.")
			  ->setId("page-state-text");

			if(!publish_refusal(m_session, {}).empty())
			{
				return;
			}
			auto* const actions = group->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");
			if(m_live->published)
			{
				// Takes the page off the site and keeps it, and its draft,
				// here.
				auto* const unpublish =
				  ui::add_button(actions, "Unpublish…", ui::button_kind::destructive, "unpublish-page");
				unpublish->clicked().connect(
				  [this]
				  {
					  ask({.title         = "Unpublish page",
					       .question      = "Take " + m_live->title +
					                   " off the site? It stays here and can be published again.",
					       .confirm_label = "Unpublish",
					       .confirm_id    = "unpublish-confirm",
					       .action        = [this] { unpublish_now(); }});
				  });
			}
			auto* const remove = ui::add_button(actions, "Delete page…", ui::button_kind::destructive, "delete-page");
			remove->clicked().connect(
			  [this]
			  {
				  ask({.title         = "Delete page",
				       .question      = "Delete the page '" + m_live->slug +
				                   "'? It leaves the site at once, with its sections and its draft.",
				       .confirm_label = "Delete page",
				       .confirm_id    = "delete-page-confirm",
				       .action        = [this] { remove_page(); }});
			  });
		}

		// ── Confirmations ─────────────────────────────────────────────────────

		void page_editor_screen::ask(confirmation question)
		{
			m_confirm = std::move(question);
			// A scripted page asks in the popup; a plain one in the form, at
			// its top, where the page load after this press puts the reader.
			// Decided at the press: a page's first render is plain HTML even
			// for a browser that runs scripts.
			const bool in_popup = Wt::WApplication::instance()->environment().ajax();
			if(in_popup)
			{
				m_dialog->set_title(m_confirm->title);
				fill_confirmation(m_dialog->content(), true);
				m_dialog->open();
				return;
			}
			if(m_confirm_host != nullptr)
			{
				fill_confirmation(m_confirm_host, false);
			}
		}

		void page_editor_screen::fill_confirmation(Wt::WContainerWidget* host, bool in_popup)
		{
			host->clear();
			auto* box = host;
			if(!in_popup)
			{
				box = host->addNew<Wt::WContainerWidget>();
				box->setId("editor-confirm");
				box->setStyleClass("editor-confirm");
				box->setAttributeValue("role", "group");
				box->setAttributeValue("aria-labelledby", "editor-confirm-question");
			}
			ui::add_paragraph(box, m_confirm->question, "editor-confirm-question")->setId("editor-confirm-question");
			if(m_confirm->details)
			{
				m_confirm->details(box);
			}

			auto* const actions = box->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");
			auto* const keep = ui::add_button(actions, "Keep editing", ui::button_kind::secondary, "confirm-keep");
			keep->clicked().connect(
			  [this, in_popup]
			  {
				  if(in_popup)
				  {
					  m_dialog->close();
					  return;
				  }
				  m_confirm.reset();
				  if(m_confirm_host != nullptr)
				  {
					  m_confirm_host->clear();
				  }
			  });
			auto* const yes =
			  ui::add_button(actions, m_confirm->confirm_label, m_confirm->confirm_kind, m_confirm->confirm_id);
			yes->clicked().connect(
			  [this, in_popup]
			  {
				  if(!m_confirm.has_value())
				  {
					  return;
				  }
				  const auto action = m_confirm->action;
				  m_confirm.reset();
				  if(in_popup)
				  {
					  // The control that opened it may be rebuilt away.
					  m_dialog->return_focus_to(*m_title_text);
					  m_dialog->close();
				  }
				  else if(m_confirm_host != nullptr)
				  {
					  // Asked and answered, whatever the action then says.
					  m_confirm_host->clear();
				  }
				  action();
			  });
		}

		// ── Writing the draft ─────────────────────────────────────────────────

		void page_editor_screen::mark_clean()
		{
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->doJavaScript(std::format("window.ntrFormDirty&&window.ntrFormDirty.clean('{}');", form_id));
			}
		}

		void page_editor_screen::mark_dirty()
		{
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->doJavaScript(std::format("window.ntrFormDirty&&window.ntrFormDirty.mark('{}');", form_id));
			}
		}

		bool page_editor_screen::may_write_draft(const std::string& verb)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return false;
			}
			// Still signed in is not still permitted: a grant revoked since
			// the render leaves the account present and the write refused.
			if(const auto refusal = draft_write_refusal(m_session, verb); !refusal.empty())
			{
				build();
				report(refusal);
				return false;
			}
			if(!m_live.has_value() || !m_content.find_page_by_id(m_page_id).has_value())
			{
				report("This page no longer exists, so nothing was saved.");
				load();
				build();
				return false;
			}
			return true;
		}

		bool page_editor_screen::valid_page_fields(const page_snapshot& state)
		{
			clear_field_error(m_slug);
			clear_field_error(m_title);
			const auto& slug = state.page.slug;

			if(slug.empty())
			{
				set_field_error(m_slug, "A page needs a slug.");
				report("The draft was not saved: the page needs a slug.");
				return false;
			}
			// The check seed_loader.cpp applies at seed time. Wt's built-in
			// httpd answers under a mounted resource's or a static
			// directory's prefix before the request reaches the application,
			// so a page slugged "admin" or "asset" is unreachable however it
			// got there — silently, with no redirect. Caught here, at the
			// draft, rather than at a Publish.
			if(paths::reserved_slugs().contains(slug))
			{
				set_field_error(m_slug, "'/" + slug + "/' is reserved by the site and cannot be a page slug.");
				report("The draft was not saved: '" + slug + "' is a reserved path prefix.");
				return false;
			}
			// slugify is what derived every existing slug, so anything it
			// would change is something no URL can carry.
			if(paths::slugify(slug) != slug)
			{
				set_field_error(m_slug, "Use lowercase letters, digits and hyphens only.");
				report("The draft was not saved: a slug may contain lowercase letters, digits and hyphens only.");
				return false;
			}
			if(state.page.title.empty())
			{
				set_field_error(m_title, "A page needs a title.");
				report("The draft was not saved: the page needs a title.");
				return false;
			}
			if(std::ranges::any_of(m_content.load_pages(false),
			                       [&](const page_entry& other) { return other.id != m_page_id && other.slug == slug; }))
			{
				set_field_error(m_slug, "Another page already uses that slug.");
				report("The draft was not saved: another page already uses the slug '" + slug + "'.");
				return false;
			}
			return true;
		}

		std::vector<placement> page_editor_screen::placements_for(const page_snapshot& state) const
		{
			// The placement fields, when shown for the key the section has.
			const auto typed = [this](const section_entry& section) -> const section_form*
			{
				const auto form = std::ranges::find(m_sections, section.id, &section_form::id);
				if(form == m_sections.end() || form->place_box == nullptr || form->place_box->isHidden() ||
				   section.asset_key.empty() || form->place_key != section.asset_key)
				{
					return nullptr;
				}
				return &*form;
			};
			const auto from_fields = [](placement& p, const section_form& form)
			{
				p.alt_text = trim(form.place_alt.control->valueText().toUTF8());
				p.credit   = trim(form.place_credit.control->valueText().toUTF8());
			};

			std::vector<placement> out;
			for(const auto& p: m_placements)
			{
				if(!p.where.starts_with("section:"))
				{
					out.push_back(p);
					continue;
				}
				// Only while its section is in `state` showing the key it was
				// written for.
				const auto section = std::ranges::find_if(state.sections, [&p](const section_entry& s)
				                                          { return placement_where(s.id) == p.where; });
				if(section == state.sections.end() || section->asset_key != p.key)
				{
					continue;
				}
				auto kept = p;
				if(const auto* const form = typed(*section))
				{
					from_fields(kept, *form);
				}
				out.push_back(std::move(kept));
			}
			// Words typed for a key with no placement yet (a tray photo named
			// without the picker).
			for(const auto& section: state.sections)
			{
				const auto* const form = typed(section);
				if(form == nullptr)
				{
					continue;
				}
				const auto where = placement_where(section.id);
				if(std::ranges::any_of(out, [&where](const placement& p) { return p.where == where; }))
				{
					continue;
				}
				placement made{.where     = where,
				               .key       = section.asset_key,
				               .from_tray = m_ctx.tray.find_by_key(section.asset_key).has_value()};
				from_fields(made, *form);
				out.push_back(std::move(made));
			}
			return out;
		}

		page_editor_screen::section_form* page_editor_screen::section_form_for(long long id)
		{
			const auto found = std::ranges::find(m_sections, id, &section_form::id);
			return found != m_sections.end() ? &*found : nullptr;
		}

		void page_editor_screen::show_placement_fields(long long id, const std::string& key, const placement* with)
		{
			auto* const form = section_form_for(id);
			if(form == nullptr || form->place_box == nullptr)
			{
				return;
			}
			form->place_key = key;
			form->place_alt.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->alt_text : ""));
			form->place_credit.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->credit : ""));
			form->place_box->show();
		}

		void page_editor_screen::hide_placement_fields(long long id)
		{
			auto* const form = section_form_for(id);
			if(form == nullptr || form->place_box == nullptr)
			{
				return;
			}
			form->place_key.clear();
			form->place_box->hide();
		}

		void page_editor_screen::key_changed(long long id)
		{
			auto* const form = section_form_for(id);
			if(form == nullptr || form->place_box == nullptr)
			{
				return;
			}
			const auto key = trim(form->asset_key.control->valueText().toUTF8());
			if(!key.empty() && key == form->place_key && !form->place_box->isHidden())
			{
				return;
			}
			const auto where  = placement_where(id);
			const auto placed = std::ranges::find_if(m_placements, [&](const placement& p)
			                                         { return p.where == where && p.key == key; });
			if(key.empty())
			{
				hide_placement_fields(id);
			}
			else if(placed != m_placements.end() &&
			        (may_edit_content(m_session) || drafter_visible_keys(m_ctx).contains(key)))
			{
				show_placement_fields(id, key, &*placed);
			}
			else if(m_ctx.tray.find_by_key(key).has_value())
			{
				show_placement_fields(id, key, nullptr);
			}
			else
			{
				hide_placement_fields(id);
			}
		}

		bool page_editor_screen::valid_images(const page_snapshot& state, image_check check, const std::string& refused)
		{
			const auto placements = placements_for(state);
			const bool drafter    = !may_edit_content(m_session);
			std::optional<std::set<std::string>> visible;
			std::vector<section_entry>           live;
			if(drafter)
			{
				visible = drafter_visible_keys(m_ctx);
				live    = m_content.load_sections(m_page_id);
			}

			std::optional<std::string> first_problem;
			for(auto& fields: m_sections)
			{
				if(fields.asset_key.control == nullptr)
				{
					continue;
				}
				clear_field_error(fields.asset_key);
				const auto section = std::ranges::find(state.sections, fields.id, &section_entry::id);
				if(section == state.sections.end() || section->asset_key.empty() ||
				   !content::section_asset_key_is_image(section->type))
				{
					continue;
				}
				const auto& key = section->asset_key;
				const auto  label = "Section " + std::to_string(section->ordinal);

				if(drafter && !visible->contains(key))
				{
					// Not the drafter's choice: what the live section shows, or
					// what the saved draft already holds there (a coach put it
					// in), is kept as it is and never shown to them.
					const auto was   = std::ranges::find(live, section->id, &section_entry::id);
					const auto saved = std::ranges::find(m_base.sections, section->id, &section_entry::id);
					const bool kept  = (was != live.end() && was->asset_key == key) ||
					                  (m_draft.has_value() && !m_draft_unreadable && saved != m_base.sections.end() &&
					                   saved->asset_key == key);
					if(!kept)
					{
						set_field_error(fields.asset_key,
						                "That key is not one you can use here. Choose an image with Choose image….");
						first_problem = first_problem.value_or(label + "'s image key is not one you can use.");
						continue;
					}
				}

				// A photo still in the tray goes on the site only with the alt
				// text its placement carries (drafts spec §4).
				if(check == image_check::all && m_ctx.tray.find_by_key(key).has_value())
				{
					const auto placed = std::ranges::find(placements, placement_where(section->id), &placement::where);
					if(placed == placements.end() || text::is_blank(placed->alt_text))
					{
						// The fields to write it in, shown now if they were
						// not (a key typed without JavaScript).
						if(fields.place_box != nullptr &&
						   (fields.place_box->isHidden() || fields.place_key != key))
						{
							show_placement_fields(fields.id, key, nullptr);
						}
						set_field_error(fields.asset_key,
						                "This photo is not on the site yet, so it needs alt text: say what it shows "
						                "in \"Alt text, as used here\".");
						first_problem = first_problem.value_or(label + "'s photo needs alt text.");
					}
				}
			}
			if(first_problem.has_value())
			{
				report(refused + *first_problem);
				return false;
			}
			return true;
		}

		page_editor_screen::write_result
		page_editor_screen::write_draft(const page_snapshot&                     state,
		                                std::vector<placement>                   placements,
		                                std::optional<std::vector<album_change>> album_changes)
		{
			draft_payload payload;
			payload.snapshot_json = to_json(state);
			payload.placements    = std::move(placements);
			payload.album_changes = album_changes.has_value() ? std::move(*album_changes) : saved_album_changes();
			// Version-checked: a draft someone else saved since this editor
			// loaded it is refused rather than overwritten. The first Save
			// draft records the revision it was started from.
			const auto expected = m_draft.has_value() ? std::optional<int>{m_draft->version} : std::nullopt;
			const auto based_on = m_draft.has_value()
			                        ? m_draft->based_on_revision
			                        : m_revisions.latest_revision_id(entity_kind::page, m_page_id).value_or(0);
			switch(m_drafts.save(entity_kind::page, m_page_id, payload, expected, m_session.user_id, based_on))
			{
			case draft_save::saved:
				return write_result::saved;
			case draft_save::stale:
				return write_result::stale;
			case draft_save::failed:
				break;
			}
			return write_result::failed;
		}

		void page_editor_screen::report_stale()
		{
			// The form is NOT rebuilt: the typing is the person's, and it is
			// still in front of them to copy.
			if(m_drafts.find(entity_kind::page, m_page_id).has_value())
			{
				report("Someone else saved this draft since you opened it. Your changes are still here; copy anything "
				       "you need, then reload.");
				return;
			}
			report("Someone else discarded this draft since you opened it. Your changes are still here; copy anything "
			       "you need, then reload.");
		}

		void page_editor_screen::save_draft()
		{
			if(!may_write_draft("saved"))
			{
				return;
			}
			const auto state = form_state();
			if(!valid_page_fields(state) || !valid_images(state))
			{
				return;
			}
			switch(write_draft(state, placements_for(state)))
			{
			case write_result::stale:
				report_stale();
				return;
			case write_result::failed:
				report("The draft could not be saved. Try again in a moment.");
				return;
			case write_result::saved:
				break;
			}
			load();
			m_just_saved     = true;
			m_just_published = false;
			build();
			mark_clean();
			announce("Saved.");
		}

		void page_editor_screen::add_section()
		{
			if(!may_write_draft("added"))
			{
				return;
			}
			// What is typed goes into the draft first, then the new section,
			// then the form is rebuilt from the draft: nothing typed is lost.
			auto state = form_state();
			if(!valid_images(state, image_check::keys_only, "The section was not added: "))
			{
				return;
			}
			long long lowest = 0;
			for(const auto& section: state.sections)
			{
				lowest = std::min(lowest, section.id);
			}
			section_entry created;
			// Negative until a Publish gives it a row: "section-new-<n>".
			created.id      = lowest - 1;
			created.page_id = m_page_id;
			created.ordinal = static_cast<int>(state.sections.size()) + 1;
			// The first registry entry, not a hardcoded "text": the registry is
			// the only list of types that exists.
			created.type = std::string{content::section_types.front().id};
			state.sections.push_back(created);

			switch(write_draft(state, placements_for(state)))
			{
			case write_result::stale:
				report_stale();
				return;
			case write_result::failed:
				report("The section could not be added. Try again in a moment.");
				return;
			case write_result::saved:
				break;
			}
			load();
			m_just_saved     = false;
			m_just_published = false;
			build();
			mark_clean();
			announce("Added a section to the draft. Choose its type.");
		}

		void page_editor_screen::remove_section(long long section_id)
		{
			if(!may_write_draft("deleted"))
			{
				return;
			}
			auto       state = form_state();
			const auto found = std::ranges::find(state.sections, section_id, &section_entry::id);
			if(found == state.sections.end())
			{
				report("That section is no longer in the draft.");
				return;
			}
			const auto ordinal = found->ordinal;
			state.sections.erase(found);
			int renumbered = 0;
			for(auto& section: state.sections)
			{
				section.ordinal = ++renumbered;
			}
			// The sections that stay: deleting the one holding a key the
			// drafter may not use is allowed, and takes the key with it.
			if(!valid_images(state, image_check::keys_only, "The section was not deleted: "))
			{
				return;
			}

			// An image the draft placed in that section goes with it: the
			// section is no longer in `state`, so placements_for drops it.
			switch(write_draft(state, placements_for(state)))
			{
			case write_result::stale:
				report_stale();
				return;
			case write_result::failed:
				report("The section could not be deleted. Try again in a moment.");
				return;
			case write_result::saved:
				break;
			}
			load();
			m_just_saved     = false;
			m_just_published = false;
			build();
			mark_clean();
			announce("Deleted section " + std::to_string(ordinal) + " from the draft.");
		}

		void page_editor_screen::discard_draft(int version)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = draft_write_refusal(m_session, "discarded"); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}
			// Tray photos the draft used stay in the tray (drafts spec §3).
			// Version-checked, as Publish is: a save that landed while the
			// question was open is not thrown away unseen.
			if(!m_drafts.discard(entity_kind::page, m_page_id, version) &&
			   m_drafts.find(entity_kind::page, m_page_id).has_value())
			{
				load();
				m_just_saved     = false;
				m_just_published = false;
				build();
				mark_clean();
				report("Someone saved this draft again, so it was not discarded.");
				return;
			}
			load();
			m_just_saved     = false;
			m_just_published = false;
			build();
			mark_clean();
			announce("Discarded the draft. This is the live page.");
		}

		void page_editor_screen::remove_page()
		{
			// The actor's ROW, re-read here and nowhere earlier. delete_page
			// cascades to every section, and the only way back is the
			// revision this handler is about to record, so the authority it
			// runs on must come from the database and not from the render
			// that built the button. Publish rights: a drafter never deletes.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			const auto current = m_content.find_page_by_id(m_page_id);
			if(!current.has_value())
			{
				report("This page no longer exists.");
				load();
				build();
				return;
			}

			// The last chance to record what the page was: delete_page cascades
			// to its sections, so after this call there is nothing left to
			// snapshot.
			const page_snapshot before{*current, m_content.load_sections(m_page_id)};
			const auto          summary = "Deleted the page '" + current->slug + "'";

			m_content.delete_page(m_page_id);
			m_revisions.record(entity_kind::page, m_page_id, to_json(before), m_session.user_id, summary);
			// Its draft goes with it: nothing could ever publish it.
			m_drafts.discard(entity_kind::page, m_page_id);
			// A deleted page leaves the public nav in this tab now.
			nav_changed();

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				mark_clean();
				app->setInternalPath(std::string{path_for(screen::pages)}, true);
				return;
			}
			report(summary + ".");
			load();
			build();
		}

		// ── Publish and Unpublish ─────────────────────────────────────────────

		void page_editor_screen::nav_changed()
		{
			if(m_ctx.on_nav_changed)
			{
				m_ctx.on_nav_changed();
			}
		}

		bool page_editor_screen::may_publish(const std::string& verb)
		{
			// The sign-in first: signed out, the tab is already on /members
			// and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return false;
			}
			if(const auto refusal = publish_refusal(m_session, verb); !refusal.empty())
			{
				build();
				report(refusal);
				return false;
			}
			if(!m_live.has_value() || !m_content.find_page_by_id(m_page_id).has_value())
			{
				report("This page no longer exists, so nothing was " + verb + ".");
				load();
				build();
				return false;
			}
			return true;
		}

		void page_editor_screen::start_publish()
		{
			if(!may_publish("published"))
			{
				return;
			}

			// Save & publish: what is typed goes into the draft first. The
			// server cannot see the browser's dirty mark, so it compares the
			// form with what it loaded — which is also how a browser without
			// JavaScript, whose Publish… is always enabled, gets the same.
			// A placement made since the draft was saved (alt text written in
			// the picker for a key the field already named) is unsaved too.
			const auto state      = form_state();
			const auto placements = placements_for(state);
			const auto saved      = m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{};
			if(to_json(state) != to_json(m_base) || placements != saved)
			{
				if(!valid_page_fields(state) || !valid_images(state))
				{
					return;
				}
				switch(write_draft(state, placements))
				{
				case write_result::stale:
					report_stale();
					return;
				case write_result::failed:
					report("The draft could not be saved, so nothing was published. Try again in a moment.");
					return;
				case write_result::saved:
					break;
				}
				load();
				m_just_saved     = true;
				m_just_published = false;
				build();
				mark_clean();
			}
			if(!m_draft.has_value() && m_live->published)
			{
				report("There is nothing new to publish.");
				return;
			}
			if(m_draft_unreadable)
			{
				report("The saved draft could not be read, so it cannot be published. Save draft replaces it with "
				       "what this form shows.");
				return;
			}

			const auto preview = describe_publish(m_ctx, m_page_id);
			// No draft: the page as it stands goes back on the site.
			// What the question describes is what may be published: a draft
			// saved before the press, where there was none, is refused.
			const auto version = std::optional<int>{m_draft.has_value() ? m_draft->version : expect_no_draft};
			ask({.title         = "Publish page",
			     .question      = m_live->published ? "Publish this draft? The live page changes at once."
			                                        : "Publish this page? It goes on the site at once.",
			     .confirm_label = "Publish",
			     .confirm_id    = "publish-confirm",
			     .action        = [this, version] { publish_now(version); },
			     .confirm_kind  = ui::button_kind::primary,
			     .details       = [this, preview](Wt::WContainerWidget* host) { add_publish_details(host, preview); }});
		}

		void page_editor_screen::add_publish_details(Wt::WContainerWidget* host, const publish_preview& preview)
		{
			auto* const details = host->addNew<Wt::WContainerWidget>();
			details->setId("publish-details");
			details->setStyleClass("publish-details");

			add_paragraph(details, preview.summary, "publish-summary")->setId("publish-summary");

			// A list under a lead sentence, each a <ul> a screen reader
			// counts; plain text, because every entry is typed text.
			const auto add_list = [details](const std::string& id, const std::string& lead,
			                                const std::vector<std::string>& entries)
			{
				if(entries.empty())
				{
					return;
				}
				add_paragraph(details, lead, "publish-list-lead")->setId(id + "-lead");
				auto* const list = details->addNew<Wt::WContainerWidget>();
				list->setHtmlTagName("ul");
				list->setId(id);
				list->setAttributeValue("aria-labelledby", id + "-lead");
				for(const auto& entry: entries)
				{
					auto* const item = list->addNew<Wt::WContainerWidget>();
					item->setHtmlTagName("li");
					ui::add_text(item, entry);
				}
			};
			add_list("publish-needs-input", "These fields still say NEEDS-INPUT:", preview.needs_input);
			add_list("publish-other-pages", "This also changes the gallery on:", preview.other_pages_with_album);
			add_list("publish-not-listed", "Images that will not show yet:", preview.not_listed);

			if(!preview.tray_photos.empty())
			{
				add_paragraph(details, "New photos going on the site:", "publish-list-lead")->setId("publish-photos-lead");
				auto* const list = details->addNew<Wt::WContainerWidget>();
				list->setHtmlTagName("ul");
				list->setId("publish-photos");
				list->setStyleClass("publish-photos");
				list->setAttributeValue("aria-labelledby", "publish-photos-lead");
				for(const auto& photo: preview.tray_photos)
				{
					auto* const item = list->addNew<Wt::WContainerWidget>();
					item->setHtmlTagName("li");
					// Through /unlisted/tray/, which serves only someone who
					// may see the tray: the photo is not public until this
					// press publishes it.
					auto* const img = item->addNew<Wt::WImage>(
					  Wt::WLink{Wt::LinkType::Url, "/unlisted/tray/" + photo.file}, Wt::WString::fromUTF8(photo.alt_text));
					img->setStyleClass("publish-photo");
					img->setAttributeValue("width", "88");
					img->setAttributeValue("height", "88");
					// The words going on the site with it, as visible text: an
					// alt attribute is read by nobody who can see the picture.
					auto* const words = item->addNew<Wt::WContainerWidget>();
					words->setStyleClass("publish-photo-words");
					ui::add_paragraph(words, "Alt text: " + photo.alt_text);
					if(!text::is_blank(photo.credit))
					{
						ui::add_paragraph(words, "Credit: " + photo.credit);
					}
				}
			}

			// Model A: one alt text per image, so a listed image re-described
			// in this draft changes on every page that shows it.
			if(!preview.alt_changes.empty())
			{
				add_paragraph(details, "Alt text that will change:", "publish-list-lead")
				  ->setId("publish-alt-changes-lead");
				auto* const list = details->addNew<Wt::WContainerWidget>();
				list->setHtmlTagName("ul");
				list->setId("publish-alt-changes");
				list->setStyleClass("publish-alt-changes");
				list->setAttributeValue("aria-labelledby", "publish-alt-changes-lead");
				for(const auto& change: preview.alt_changes)
				{
					auto* const item = list->addNew<Wt::WContainerWidget>();
					item->setHtmlTagName("li");
					ui::add_paragraph(item, change.key, "publish-alt-key");
					ui::add_paragraph(item, "Now: " + (change.old_alt.empty() ? std::string{"(none)"} : change.old_alt));
					ui::add_paragraph(item, "After publishing: " + change.new_alt);
					if(!change.also_shown_on.empty())
					{
						ui::add_paragraph(item, "Also shown on: " + text::join(change.also_shown_on, ", "));
					}
				}
			}
		}

		void page_editor_screen::publish_now(std::optional<int> draft_version)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			const auto old_slug = m_live.has_value() ? m_live->slug : std::string{};
			const auto result   = publish_page_draft(m_ctx, m_page_id, {}, draft_version);
			switch(result.outcome)
			{
			case publish_outcome::published:
			case publish_outcome::albums_failed:
			{
				load();
				m_just_saved     = false;
				m_just_published = result.outcome == publish_outcome::published;
				build();
				mark_clean();
				if(result.outcome == publish_outcome::published)
				{
					announce(result.message);
				}
				else
				{
					report(result.message);
				}
				nav_changed();
				// The draft may have moved the page to a new slug: the address
				// follows, without re-dispatching this screen.
				if(m_live.has_value() && m_live->slug != old_slug)
				{
					if(auto* const app = Wt::WApplication::instance(); app != nullptr)
					{
						app->setInternalPath(editor_path(m_live->slug), false);
					}
				}
				return;
			}
			case publish_outcome::refused:
				if(!publish_refusal(m_session, {}).empty())
				{
					// The actor lost publish rights: the screen loses its
					// publish controls with the refusal.
					build();
				}
				report(result.message);
				return;
			case publish_outcome::media_failed:
			case publish_outcome::content_failed:
				report(result.message);
				return;
			}
		}

		void page_editor_screen::unpublish_now()
		{
			if(!may_publish("unpublished"))
			{
				return;
			}
			if(!unpublish_page(m_ctx, m_page_id))
			{
				report("The page could not be taken off the site. It may be off it already; this shows it as it is "
				       "now.");
				load();
				build();
				return;
			}
			load();
			m_just_published = false;
			build();
			announce("Unpublished. The page is off the site; it stays here, with its draft, and can be published "
			         "again.");
			nav_changed();
		}

		void page_editor_screen::build_album(Wt::WContainerWidget* const block,
		                                     const std::string&          prefix,
		                                     Wt::WFormWidget* const      album_field,
		                                     const int                   ordinal)
		{
			auto* const album = block->addNew<Wt::WContainerWidget>();
			album->setStyleClass("album-photos");
			add_heading(album, "h5", "Photos in this album");

			auto* const list = album->addNew<Wt::WContainerWidget>();
			list->setId(prefix + "-album-photos");
			render_album_photos(list, prefix, trim(album_field->valueText().toUTF8()));
			// The album the field names NOW, so a typed name shows what that
			// album already holds before anything is added to it.
			// It reads the image list on the server: the sign-in first, and
			// nothing after a sign-out.
			album_field->changed().connect(list,
			                               [this, list, prefix, album_field]
			                               {
				                               if(refresh_actor(m_users, m_session, m_on_signed_out) ==
				                                  actor_state::signed_out)
				                               {
					                               return;
				                               }
				                               render_album_photos(list, prefix,
				                                                   trim(album_field->valueText().toUTF8()));
			                               });

			auto* const actions = album->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			// Whoever may write this draft: an album change waits for Publish
			// like every other change made here (drafts spec §5).
			if(may_draft(m_session))
			{
				const bool coach = may_edit_content(m_session);
				actions->addNew<ui::scripted_slot>(
				  [this, prefix, album_field, ordinal](Wt::WContainerWidget* const host)
				  {
					  auto* const add = ui::add_button(host, "Add image to this album", ui::button_kind::secondary, prefix + "-album-add");
					  add->setAttributeValue("aria-haspopup", "dialog");
					  // The visible words first (WCAG 2.5.3), then which section:
					  // a page of galleries has one of these per section.
					  add->setAttributeValue("aria-label",
					                         "Add image to this album: section " + std::to_string(ordinal));
					  add->clicked().connect([this, prefix, album_field] { open_album_picker(album_field, prefix); });
				  },
				  [this, prefix, album_field, coach](Wt::WContainerWidget* const host)
				  { build_album_form(host, prefix, album_field, coach); });
			}

			// /admin/media is a coach's screen, and its album editing is live.
			if(may_edit_content(m_session))
			{
				auto* const edit = actions->addNew<Wt::WAnchor>(ui::page_link(std::string{path_for(screen::media)}));
				edit->setId(prefix + "-album-edit-link");
				set_plain_text(edit, "Edit captions and order");
			}
		}

		std::vector<album_change> page_editor_screen::saved_album_changes() const
		{
			return m_draft.has_value() ? m_draft->payload.album_changes : std::vector<album_change>{};
		}

		void page_editor_screen::render_album_photos(Wt::WContainerWidget* const list,
		                                             const std::string&          prefix,
		                                             const std::string&          album)
		{
			list->clear();
			if(album.empty())
			{
				add_paragraph(list, "Name the album above to see its photos.", "field-help");
				return;
			}

			// A fresh read every time: an add from this screen, or an edit on
			// /admin/media in another tab, shows here on the next render.
			const auto loaded = m_ctx.manifest.load();
			if(loaded.parse_failed)
			{
				add_paragraph(list,
				              "The image list (media/manifest.json) could not be read, so this album's photos cannot "
				              "be shown. Open Media to see what is wrong with it.");
				return;
			}

			// The album as this draft has it: the live photos in album order,
			// each this draft removes still listed and marked, then the ones
			// it adds.
			struct album_row
			{
				std::string key;
				std::string caption;
				bool        added{false};
				bool        removed{false};
			};
			const auto changes = saved_album_changes();
			const auto pending = [&changes, &album](const std::string& key, bool add)
			{
				return std::ranges::any_of(changes, [&](const album_change& c)
				                           { return c.album == album && c.key == key && c.add == add; });
			};

			std::vector<media_item_entry> items;
			for(const auto& item: loaded.document.media_items)
			{
				if(item.album == album)
				{
					items.push_back(item);
				}
			}
			std::ranges::stable_sort(items, {}, &media_item_entry::ordinal);
			std::vector<album_row> rows;
			for(const auto& item: items)
			{
				rows.push_back({.key = item.asset_key, .caption = item.caption, .removed = pending(item.asset_key, false)});
			}
			const auto where = "album:" + album;
			for(const auto& change: changes)
			{
				if(change.album != album || !change.add ||
				   std::ranges::find(rows, change.key, &album_row::key) != rows.end())
				{
					continue;
				}
				auto caption = change.caption;
				if(caption.empty())
				{
					const auto placed = std::ranges::find_if(m_placements, [&](const placement& p)
					                                         { return p.where == where && p.key == change.key; });
					caption = placed != m_placements.end() ? placed->caption : std::string{};
				}
				rows.push_back({.key = change.key, .caption = caption, .added = true});
			}
			if(rows.empty())
			{
				add_paragraph(list, "No photos in this album yet.");
				return;
			}

			// Without administer_site, only what drafter_visible_keys names
			// (drafts spec §5): any other photo is a count, with no picture,
			// alt text or caption — an album nothing published shows can
			// hold a staff photo as well as any other.
			const bool coach      = may_edit_content(m_session);
			const auto visible    = coach ? std::set<std::string>{} : drafter_visible_keys(m_ctx);
			const bool may_change = may_draft(m_session);
			std::size_t           hidden = 0;
			int                   buttons = 0;
			Wt::WContainerWidget* ul      = nullptr;
			for(const auto& row: rows)
			{
				if(!coach && !visible.contains(row.key))
				{
					++hidden;
					continue;
				}
				if(ul == nullptr)
				{
					ul = list->addNew<Wt::WContainerWidget>();
					ul->setHtmlTagName("ul");
					ul->setStyleClass("worklist-list");
				}
				auto* const li = ul->addNew<Wt::WContainerWidget>();
				li->setHtmlTagName("li");
				li->setStyleClass("worklist-row");

				// The words this draft gives the image here, else the image
				// list's: the picture is what this list is about, so its alt
				// text is what a screen reader should hear.
				const auto placed = std::ranges::find_if(m_placements, [&](const placement& p)
				                                         { return p.where == where && p.key == row.key; });
				const auto asset  = std::ranges::find(loaded.document.assets, row.key, &asset_entry::key);
				std::string url;
				std::string alt = placed != m_placements.end() ? placed->alt_text : std::string{};
				if(asset != loaded.document.assets.end())
				{
					if(!media::is_pending_path(asset->path))
					{
						url = std::string{paths::media_prefix} + asset->path;
					}
					if(alt.empty())
					{
						alt = asset->alt_text;
					}
				}
				else if(const auto photo = m_ctx.tray.find_by_key(row.key); photo.has_value())
				{
					url = std::string{paths::unlisted_prefix} + "tray/" + photo->file;
				}
				if(!url.empty())
				{
					auto* const thumb =
					  li->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, url}, Wt::WString::fromUTF8(alt));
					thumb->setStyleClass("worklist-thumb");
					thumb->setAttributeValue("width", "44");
					thumb->setAttributeValue("height", "44");
					thumb->setAttributeValue("loading", "lazy");
				}
				else
				{
					// No public address yet (an unfinished upload), or no
					// image under the key at all: words, never a broken image.
					add_text(li, "No picture", "worklist-badge");
				}

				auto* const details = li->addNew<Wt::WContainerWidget>();
				details->setStyleClass("worklist-details");
				add_text(details, row.key, "worklist-key");
				if(!row.caption.empty())
				{
					add_text(details, row.caption, "worklist-meta");
				}
				if(row.added || row.removed)
				{
					// In words: what is pending is not a colour.
					add_text(details, row.added ? "Added in this draft" : "Removed in this draft", "worklist-badge");
				}

				if(may_change && !row.removed)
				{
					auto* const remove = ui::add_button(li, "Remove from this album", ui::button_kind::destructive,
					                                    prefix + "-album-remove-" + std::to_string(buttons++),
					                                    ui::button_size::small);
					// Every row's button would otherwise share one name.
					remove->setAttributeValue("aria-label", "Remove " + row.key + " from this album");
					remove->clicked().connect([this, album, prefix, key = row.key]
					                          { remove_from_album(album, key, prefix); });
				}
			}
			if(hidden > 0)
			{
				add_paragraph(list,
				              hidden == 1 ? std::string{"1 other photo a coach added."}
				                          : std::to_string(hidden) + " other photos a coach added.",
				              "field-help")
				  ->setId(prefix + "-album-hidden");
			}
		}

		void page_editor_screen::open_album_picker(Wt::WFormWidget* const album_field, const std::string& prefix)
		{
			// The sign-in first, as every press that sends server data:
			// signed out, the tab is already on /members and nothing below
			// may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			const auto album = trim(album_field->valueText().toUTF8());
			if(album.empty())
			{
				report("Name the album first");
				return;
			}

			// What an upload's SVG cleaner removed, said with the result.
			auto removed = std::make_shared<std::string>();
			// Set by a Done the draft took.
			auto added = std::make_shared<bool>(false);

			picker_options options{
			  .title       = "Add an image to " + album,
			  // Empty: an adopt suggests its key from the filename, and the
			  // field here names an album, never an image.
			  .prefill_key = {},
			  .removed     = [removed](const std::string& sentence) { *removed = sentence; }};
			// The tray as well: the placement carries the alt text a photo
			// from it needs.
			options.show_tray = true;
			const placement_hook hook{
			  .where   = "album:" + album,
			  // A photo is added once, so there is never an earlier placement
			  // here for the key chosen.
			  .current = [] { return std::optional<placement>{}; },
			  .placed  = [this, album, added](const placement& made, const picker_review& step)
			  {
				  *added = add_to_album(album, made, step.report);
				  return *added;
			  }};
			options.finish_step = [ctx = m_ctx, hook](const picker_review& step, const std::string& key)
			{ build_placement_step(step, ctx, hook, key, true); };

			open_image_picker(*m_picker, m_ctx, options,
			                  [this, prefix, added, removed](const std::string&)
			                  {
				                  if(!*added)
				                  {
					                  return;
				                  }
				                  // The editor was rebuilt from the draft: focus goes to
				                  // this section's new Add button.
				                  if(auto* const button = m_body->findById(prefix + "-album-add"); button != nullptr)
				                  {
					                  m_picker->return_focus_to(*button);
				                  }
				                  auto message = std::string{
				                    "Added to the draft. It goes on the site when the page is published."};
				                  if(!removed->empty())
				                  {
					                  message += " " + *removed;
				                  }
				                  announce(message);
			                  });
		}

		void page_editor_screen::build_album_form(Wt::WContainerWidget* const host,
		                                          const std::string&          prefix,
		                                          Wt::WFormWidget* const      album_field,
		                                          const bool                  coach)
		{
			auto* const form = host->addNew<Wt::WContainerWidget>();
			form->setId(prefix + "-album-new");
			form->setStyleClass("album-new-form");
			add_heading(form, "h6", "Add an image to this album");
			add_paragraph(form,
			              coach ? "Type the key of an image in the image list or a photo in the tray. Every key is "
			                      "listed on the Media screen, where an album change goes on the site at once."
			                    : "Type the key of a photo in the tray (the Photos tab shows each one's key) or of "
			                      "an image the site already shows.",
			              "field-help");
			add_form_field(form, prefix + "-album-new-key", "Image key", std::make_unique<Wt::WLineEdit>(), false);
			add_form_field(form, prefix + "-album-new-alt", "Alt text, as used here", std::make_unique<Wt::WLineEdit>(),
			               false);
			add_form_field(form, prefix + "-album-new-credit", "Credit", std::make_unique<Wt::WLineEdit>(), false);
			add_form_field(form, prefix + "-album-new-caption", "Caption", std::make_unique<Wt::WLineEdit>(), false);
			auto* const submit =
			  ui::add_button(form, "Add to this album", ui::button_kind::secondary, prefix + "-album-new-submit");
			submit->clicked().connect([this, prefix, album_field] { submit_album_form(prefix, album_field); });
		}

		void page_editor_screen::submit_album_form(const std::string& prefix, Wt::WFormWidget* const album_field)
		{
			const auto control = [this, &prefix](const std::string& suffix)
			{ return dynamic_cast<Wt::WFormWidget*>(m_body->findById(prefix + suffix)); };
			auto* const key_field = control("-album-new-key");
			auto* const alt_field = control("-album-new-alt");
			if(key_field == nullptr || alt_field == nullptr)
			{
				return;
			}
			const form_field key_ff{key_field, dynamic_cast<Wt::WText*>(m_body->findById(prefix + "-album-new-key-error"))};
			const form_field alt_ff{alt_field, dynamic_cast<Wt::WText*>(m_body->findById(prefix + "-album-new-alt-error"))};
			clear_field_error(key_ff);
			clear_field_error(alt_ff);
			const auto value = [&control](const std::string& suffix)
			{
				auto* const field = control(suffix);
				return field != nullptr ? trim(field->valueText().toUTF8()) : std::string{};
			};

			const auto album = trim(album_field->valueText().toUTF8());
			if(album.empty())
			{
				report("Name the album first");
				return;
			}
			const auto key = value("-album-new-key");
			if(key.empty())
			{
				set_field_error(key_ff, "Type the key of the image to add.");
				report("Nothing was added: type the key of the image to add.");
				return;
			}

			placement made{.where = "album:" + album, .key = key, .alt_text = value("-album-new-alt"),
			               .credit = value("-album-new-credit"), .caption = value("-album-new-caption")};
			const auto loaded = m_ctx.manifest.load();
			const auto asset  = std::ranges::find(loaded.document.assets, key, &asset_entry::key);
			if(asset != loaded.document.assets.end())
			{
				made.base_alt = asset->alt_text;
				if(made.alt_text.empty())
				{
					made.alt_text = asset->alt_text;
				}
			}
			else if(m_ctx.tray.find_by_key(key).has_value())
			{
				made.from_tray = true;
				if(made.alt_text.empty())
				{
					set_field_error(alt_ff, "This photo is not on the site yet, so it needs alt text: say what it "
					                        "shows.");
					report("Nothing was added: the photo needs alt text.");
					return;
				}
			}
			else if(may_edit_content(m_session))
			{
				set_field_error(key_ff, "No image or tray photo has that key.");
				report("Nothing was added: no image or tray photo has that key.");
				return;
			}
			// A drafter's unknown key falls through to add_to_album's
			// refusal, the same words as a key they may not see, so it does
			// not say which keys exist.

			if(!add_to_album(album, made, [this](const std::string& why) { report("Nothing was added: " + why); }))
			{
				return;
			}
			announce("Added to the draft. It goes on the site when the page is published.");
		}

		bool page_editor_screen::add_to_album(const std::string&                             album,
		                                      const placement&                               made,
		                                      const std::function<void(const std::string&)>& refuse)
		{
			// The actor as the database has it now, like every draft write;
			// a refusal is said in the popup, where the press was.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return false;
			}
			if(const auto refusal = draft_write_refusal(m_session, "added"); !refusal.empty())
			{
				refuse(refusal);
				return false;
			}
			if(!m_live.has_value() || !m_content.find_page_by_id(m_page_id).has_value())
			{
				refuse("This page no longer exists, so nothing was added.");
				return false;
			}
			if(!may_edit_content(m_session) && !drafter_visible_keys(m_ctx).contains(made.key))
			{
				refuse("That image is not one you can add here.");
				return false;
			}
			const auto loaded = m_ctx.manifest.load();
			if(loaded.parse_failed)
			{
				refuse("The image list could not be read, so nothing was added.");
				return false;
			}
			// A photo still in the tray goes on the site only with its words.
			if(made.from_tray && text::is_blank(made.alt_text))
			{
				refuse("This photo is not on the site yet, so it needs alt text: say what it shows.");
				return false;
			}

			auto       changes = saved_album_changes();
			const auto change_for = [&](bool add)
			{
				return std::ranges::find_if(changes, [&](const album_change& c)
				                            { return c.album == album && c.key == made.key && c.add == add; });
			};
			const bool live = std::ranges::any_of(loaded.document.media_items, [&](const media_item_entry& item)
			                                      { return item.album == album && item.asset_key == made.key; });
			if(const auto removal = change_for(false); removal != changes.end())
			{
				// Removed in this draft: adding it back undoes the removal.
				changes.erase(removal);
			}
			else if(live || change_for(true) != changes.end())
			{
				refuse("That image is already in this album.");
				return false;
			}
			else
			{
				changes.push_back({.album = album, .key = made.key, .add = true, .caption = made.caption});
			}

			// What is typed goes into the draft with it, as Add section does,
			// so the rebuild from the draft loses nothing.
			const auto state      = form_state();
			auto       placements = placements_for(state);
			std::erase_if(placements, [&made](const placement& p) { return p.where == made.where && p.key == made.key; });
			placements.push_back(made);
			switch(write_draft(state, std::move(placements), std::move(changes)))
			{
			case write_result::stale:
				refuse("Someone else saved this draft since you opened it, so nothing was added. Close this, "
				            "copy anything you need, then reload.");
				return false;
			case write_result::failed:
				refuse("The image could not be added to the draft. Try again in a moment.");
				return false;
			case write_result::saved:
				break;
			}
			load();
			m_just_saved     = false;
			m_just_published = false;
			build();
			mark_clean();
			return true;
		}

		void page_editor_screen::remove_from_album(const std::string& album, const std::string& key,
		                                           const std::string& prefix)
		{
			if(!may_write_draft("removed"))
			{
				return;
			}
			if(!may_edit_content(m_session) && !drafter_visible_keys(m_ctx).contains(key))
			{
				report("That photo is not one you can remove here.");
				return;
			}

			auto       changes    = saved_album_changes();
			const auto state      = form_state();
			auto       placements = placements_for(state);
			std::string message;
			const auto  added = std::ranges::find_if(changes, [&](const album_change& c)
			                                         { return c.album == album && c.key == key && c.add; });
			if(added != changes.end())
			{
				// Added in this draft: taking it out undoes the add, and the
				// words written for it go too.
				changes.erase(added);
				std::erase_if(placements,
				              [&](const placement& p) { return p.where == "album:" + album && p.key == key; });
				message = "Taken out of the draft.";
			}
			else if(std::ranges::any_of(changes, [&](const album_change& c)
			                            { return c.album == album && c.key == key && !c.add; }))
			{
				report("That photo is already removed in this draft.");
				return;
			}
			else
			{
				const auto loaded = m_ctx.manifest.load();
				if(!std::ranges::any_of(loaded.document.media_items, [&](const media_item_entry& item)
				                        { return item.album == album && item.asset_key == key; }))
				{
					report("That photo is no longer in this album.");
					return;
				}
				changes.push_back({.album = album, .key = key, .add = false});
				message = "Removed from the album in the draft. It leaves the site when the page is published.";
			}

			switch(write_draft(state, std::move(placements), std::move(changes)))
			{
			case write_result::stale:
				report_stale();
				return;
			case write_result::failed:
				report("The photo could not be removed in the draft. Try again in a moment.");
				return;
			case write_result::saved:
				break;
			}
			load();
			m_just_saved     = false;
			m_just_published = false;
			build();
			mark_clean();
			// The pressed button is gone with the rebuild: this album's Add,
			// else its list.
			ui::focus_in_place({prefix + "-album-add", prefix + "-album-photos"});
			announce(message);
		}

	} // namespace

	std::string describe_page_change(const page_snapshot& before, const page_snapshot& after)
	{
		std::vector<std::string> changed;

		// Lowercase field names, and the same words the editor's labels use, so
		// a history row reads as a sentence about the form someone filled in.
		note_if_changed(changed, before.page.slug, after.page.slug, "slug");
		note_if_changed(changed, before.page.title, after.page.title, "title");
		note_if_changed(changed, before.page.nav_label, after.page.nav_label, "nav label");
		note_if_changed(changed, before.page.meta_description, after.page.meta_description, "meta description");
		note_if_changed(changed, before.page.nav_order, after.page.nav_order, "nav order");
		if(before.page.published != after.page.published)
		{
			// The word either way — the history screen is text, and "published:
			// false" is not something a colour can say.
			changed.emplace_back(after.page.published ? "published (now live)" : "published (now a draft)");
		}

		if(before.sections.size() != after.sections.size())
		{
			changed.emplace_back("sections (" + std::to_string(before.sections.size()) + " to " +
			                     std::to_string(after.sections.size()) + ")");
		}
		else
		{
			for(std::size_t i = 0; i < before.sections.size(); ++i)
			{
				const auto& b = before.sections[i];
				const auto& a = after.sections[i];
				if(b.id != a.id || b.ordinal != a.ordinal || b.type != a.type || b.heading != a.heading ||
				   b.body != a.body || b.asset_key != a.asset_key)
				{
					changed.emplace_back("section content");
					break;
				}
			}
		}

		if(changed.empty())
		{
			// Never empty. A save that changed nothing is worth seeing: it is
			// the answer to "I edited this, why does it still look wrong".
			return "Saved with no changes";
		}

		std::string out = "Changed ";
		for(std::size_t i = 0; i < changed.size(); ++i)
		{
			if(i > 0)
			{
				out += i + 1 == changed.size() ? " and " : ", ";
			}
			out += changed[i];
		}
		return out;
	}

	std::unique_ptr<Wt::WWidget> make_page_list(const render_context& ctx)
	{
		return std::make_unique<page_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_page_editor(const std::string& slug, const render_context& ctx)
	{
		const auto page = ctx.content.find_page(slug);
		if(!page.has_value())
		{
			return nullptr;
		}
		return std::make_unique<page_editor_screen>(*page, ctx);
	}
} // namespace admin
