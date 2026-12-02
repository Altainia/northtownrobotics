#include "sponsor_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/draft_publish.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "content/section_types.hpp"
#include "links.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	namespace
	{
		std::string editor_path(long long id)
		{
			return std::format("{}/{}", path_for(screen::sponsors), id);
		}

		// Index into content::sponsor_tiers for a stored tier, or npos.
		//
		// Deliberately NOT falling back to index 0. The picker's index is what
		// save() writes back, so a fallback would mean opening a sponsor whose
		// tier is a typo and saving for any reason at all — a corrected URL,
		// nothing to do with the tier — silently rewrote that tier to
		// "Business". See build() for what an unrepresentable tier gets instead.
		std::size_t tier_index(const std::string& tier)
		{
			const auto found = std::ranges::find(content::sponsor_tiers, tier);
			return found == content::sponsor_tiers.end()
			         ? std::string::npos
			         : static_cast<std::size_t>(std::ranges::distance(content::sponsor_tiers.begin(), found));
		}

		// The word, never a colour. WCAG 1.4.1, and a screen reader reads
		// nothing at all off a red dot.
		// Whether the sponsors page shows this sponsor: Live, in a tier it
		// draws.
		bool is_shown(const sponsor_entry& sponsor) { return sponsor.published && tier_is_renderable(sponsor.tier); }

		std::string shown_word(const sponsor_entry& sponsor)
		{
			if(!sponsor.published)
			{
				return "No — not on site";
			}
			return tier_is_renderable(sponsor.tier) ? "Yes" : "No — tier not shown";
		}

		// ── The sponsors list ─────────────────────────────────────────────────

		class sponsor_list_screen: public admin_shell
		{
		public:
			explicit sponsor_list_screen(const render_context& ctx);

		private:
			void build();
			void create_sponsor();

			// A reference to the store, never to the render_context: that struct
			// is a stack temporary that dies with the render, while these
			// handlers fire long afterwards.
			content_db&           m_content;
			draft_db&             m_drafts;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		sponsor_list_screen::sponsor_list_screen(const render_context& ctx):
		  admin_shell{screen::sponsors, "Sponsors"},
		  m_content{ctx.content},
		  m_drafts{ctx.drafts},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out}
		{
			attach_status("sponsor-list-summary", /*with_live_region=*/false);
			m_body    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void sponsor_list_screen::create_sponsor()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused. A drafter may
			// create one: it starts Not on site, and only a coach's Publish
			// puts it there.
			if(const auto refusal = draft_write_refusal(m_session, "created"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			int highest_order = 0;
			for(const auto& sponsor: m_content.load_sponsors_all())
			{
				highest_order = std::max(highest_order, sponsor.sort_order);
			}

			sponsor_entry created;
			created.name = "Untitled sponsor";
			// The first registry entry, not a hardcoded "Business": that array is
			// the only list of tiers that exists, and a default naming a tier
			// removed from it would create a sponsor that renders nowhere.
			created.tier       = std::string{content::sponsor_tiers.front()};
			created.sort_order = highest_order + 1;
			// Not on site until it is published (robot_editor.cpp's create).
			created.published = false;
			const auto id     = m_content.add_sponsor(created);

			announce("Created a sponsor. It is not on the site until it is published.");

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(editor_path(id), true);
				return;
			}
			build();
		}

		void sponsor_list_screen::build()
		{
			m_body->clear();

			add_paragraph(m_body,
			              "Every sponsor, including any whose tier the site cannot show and any that is Not on "
			              "site. A new sponsor starts Not on site, and is left off the sponsors page until it is "
			              "published.");

			auto* const create = ui::add_button(m_body, "New sponsor", ui::button_kind::primary, "new-sponsor");
			create->clicked().connect([this] { create_sponsor(); });

			auto* const rows = ui::add_scrolling_table(m_body, "All sponsors", {"Name", "Tier", "Order", "On the site"});

			for(const auto& sponsor: m_content.load_sponsors_all())
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const name_cell = row->addNew<Wt::WContainerWidget>();
				name_cell->setHtmlTagName("td");

				auto* const link =
				  name_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(sponsor.id)));
				// Format before text: a sponsor name is person-typed.
				set_plain_text(link, sponsor.name);
				// The visible text stays inside the accessible name, as WCAG
				// 2.5.3 requires; without the rest of the sentence every row's
				// link says nothing about what following it does.
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + sponsor.name));

				add_cell(row, sponsor.tier, "sponsor-row-tier");
				add_cell(row, std::to_string(sponsor.sort_order), "sponsor-row-order");
				// The column exists because a mistyped tier is otherwise
				// invisible from every screen at once: the sponsor is absent from
				// the public page and indistinguishable on this one. The style
				// class beside the word is decoration only.
				add_cell(row,
				         shown_word(sponsor) +
				           (m_drafts.find(entity_kind::sponsor, sponsor.id).has_value() ? ", with a draft" : ""),
				         is_shown(sponsor) ? "state state-published" : "state state-draft");
			}
		}

		// ── One sponsor's editor ──────────────────────────────────────────────

		// The id of the editor's form: what form_dirty.js marks dirty and
		// what every control it relabels names (data-dirty-for).
		const std::string form_id = "sponsor-editor-form";
		// Where a sponsor's logo is used, in a draft's placements.
		const std::string logo_where = "sponsor-logo";

		std::string preview_path(long long id)
		{
			return editor_path(id) + "/preview";
		}

		// A sponsor on drafts (drafts spec §7, Part B), as robot_editor.cpp's
		// robot without its gallery: the fields (tier and order among them),
		// the logo placed from the picker (the tray, and its alt text as used
		// here), and the shared frame's banner, bar, "This sponsor" block and
		// confirmations. Every write is the draft; only Publish changes the
		// sponsor on the site.
		class sponsor_editor_screen: public admin_shell
		{
		public:
			sponsor_editor_screen(const sponsor_entry& sponsor, const render_context& ctx);

		private:
			void load();
			void build();
			void build_title();
			frame_state frame_now() const;
			void build_fields(Wt::WContainerWidget* parent);

			// What the form holds now, over the draft (or live) sponsor.
			sponsor_entry form_state() const;
			bool may_write_draft(const std::string& verb);
			// Also completes a bare domain in `state.url`, as it is saved.
			bool valid_fields(sponsor_entry& state, const std::string& refused = "The draft was not saved");
			bool valid_logo(const sponsor_entry& state);
			std::vector<placement> placements_for(const sponsor_entry& state) const;
			draft_save write_draft(const sponsor_entry& state, std::vector<placement> placements);
			void report_stale();
			void rebuilt(bool just_saved);

			void show_logo_fields(const std::string& key, const placement* with);
			void hide_logo_fields();
			void logo_key_changed();

			void save_draft();
			void discard_draft(int version);
			void start_publish();
			void publish_now(std::optional<int> draft_version);
			void unpublish_now();
			bool may_publish(const std::string& verb);
			void remove_sponsor();

			// References to the stores, never to the render_context, which is
			// a stack temporary.
			content_db&           m_content;
			revision_db&          m_revisions;
			draft_db&             m_drafts;
			auth::user_db&        m_users;
			// render_context's own sign-out callback: a press by an account
			// that has since been REMOVED must end the session rather than
			// merely refuse (revocation.hpp).
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_sponsor_id{0};

			// What load() read: the live sponsor, its draft, and what the form
			// starts from (the draft's sponsor, or the live one).
			std::optional<sponsor_entry> m_live;
			std::optional<draft_entry>   m_draft;
			sponsor_entry                m_base;
			bool                         m_draft_unreadable{false};
			// The draft's placements, and any made in the picker since.
			std::vector<placement>       m_placements;
			bool                         m_just_saved{false};
			bool                         m_just_published{false};
			// False when the form's tier is not one of the three the site
			// renders. The picker then carries an extra "keep it" entry at
			// index 0, and form_state() shifts by one and keeps the tier as
			// it is while that entry is still selected.
			bool                         m_tier_known{true};

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_title_pills{nullptr};
			Wt::WContainerWidget* m_body{nullptr};

			form_field m_name;
			form_field m_tier;
			form_field m_url;
			form_field m_logo_asset_key;
			form_field m_sort_order;
			// The logo's placement fields, plain form fields so a photo from
			// the tray can be described without JavaScript: shown while the
			// key is a tray photo or has a placement, and read for the key
			// they were shown for (m_logo_place_key) only.
			Wt::WContainerWidget* m_logo_place_box{nullptr};
			form_field            m_logo_alt;
			form_field            m_logo_credit;
			std::string           m_logo_place_key;

			// A COPY of the context: the picker's handlers fire long after
			// the render that built this screen has returned.
			render_context    m_ctx;
			// Built here, outside m_body (which build() clears), never in an
			// Ajax update.
			ui::modal_dialog* m_picker{nullptr};
			std::unique_ptr<draft_editor_frame> m_frame;
		};

		sponsor_editor_screen::sponsor_editor_screen(const sponsor_entry& sponsor, const render_context& ctx):
		  admin_shell{screen::sponsors, "Edit sponsor"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_drafts{ctx.drafts},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_sponsor_id{sponsor.id},
		  m_ctx{ctx}
		{
			// The <h1> is the shell's and says only "Edit sponsor"; this says
			// which sponsor, with its Live / Not on site pill. build() fills
			// both (page_editor_screen's constructor says why not here).
			auto* const title_row = body()->addNew<Wt::WContainerWidget>();
			title_row->setStyleClass("editor-title-row");
			m_title_text = title_row->addNew<Wt::WText>();
			m_title_text->setHtmlTagName("h2");
			m_title_text->setInline(false);
			m_title_text->setStyleClass("admin-entity-title");
			m_title_text->setId("sponsor-editor-title");
			m_title_pills = title_row->addNew<Wt::WContainerWidget>();
			m_title_pills->setStyleClass("editor-title-pills");

			// Both outside m_body, which build() clears: a message about
			// what just happened must survive the rebuild it triggered.
			attach_status("sponsor-editor-summary");
			status().live()->setId("sponsor-editor-live");

			m_body = body()->addNew<Wt::WContainerWidget>();
			m_body->setStyleClass("page-editor-form");
			m_picker           = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			auto* const dialog = body()->addNew<ui::modal_dialog>("editor-dialog", "Confirm");
			m_frame            = std::make_unique<draft_editor_frame>(m_body, form_id,
			                                                         frame_words{.kind_noun    = "sponsor",
			                                                                     .this_heading = "This sponsor",
			                                                                     .delete_label = "Delete sponsor…",
			                                                                     .publish_id   = "publish-sponsor",
			                                                                     .this_id      = "this-sponsor"},
			                                                         *dialog, ctx);
			m_frame->set_focus_target(m_title_text);
			load();
			build();
		}

		void sponsor_editor_screen::load()
		{
			m_live             = m_content.find_sponsor_by_id(m_sponsor_id);
			m_draft            = m_drafts.find(entity_kind::sponsor, m_sponsor_id);
			m_draft_unreadable = false;
			m_placements       = m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{};
			if(!m_live.has_value())
			{
				return;
			}
			std::optional<sponsor_entry> parsed;
			if(m_draft.has_value())
			{
				parsed             = sponsor_from_json(m_draft->payload.snapshot_json);
				m_draft_unreadable = !parsed.has_value();
			}
			m_base = parsed.value_or(*m_live);
			// The live row's identity and state, whatever the draft says:
			// neither is the draft's to change.
			m_base.id        = m_live->id;
			m_base.published = m_live->published;
		}

		void sponsor_editor_screen::rebuilt(bool just_saved)
		{
			load();
			m_just_saved     = just_saved;
			m_just_published = false;
			build();
			m_frame->mark_clean();
		}

		void sponsor_editor_screen::build()
		{
			m_body->clear();
			m_name = m_tier = m_url = m_logo_asset_key = m_sort_order = {};
			m_logo_alt = m_logo_credit = {};
			m_logo_place_box = nullptr;
			m_logo_place_key.clear();
			m_title_pills->clear();

			if(!m_live.has_value())
			{
				// Deleted underneath this editor, by another coach or by this
				// one in another tab.
				set_plain_text(m_title_text, "");
				add_paragraph(m_body, "This sponsor no longer exists.");
				return;
			}

			build_title();
			const auto state = frame_now();
			m_frame->add_banner(m_body, state);
			// Without JavaScript a confirmation is part of the page, here at
			// the top, where a page load puts the reader.
			m_frame->add_confirm_host(m_body);
			build_fields(m_body);
			m_frame->add_bar(
			  m_body, state, [this] { save_draft(); }, [this] { start_publish(); },
			  [this](int version) { discard_draft(version); });
			m_frame->add_this_block(
			  m_body, state, [this] { unpublish_now(); }, [this] { remove_sponsor(); },
			  "Take " + m_live->name + " off the sponsors page? It stays here and can be published again.",
			  "Delete the sponsor '" + m_live->name + "'? It leaves the site at once, with its draft.");
		}

		frame_state sponsor_editor_screen::frame_now() const
		{
			return frame_state{
			  .live             = m_live->published,
			  .draft            = m_draft,
			  .draft_unreadable = m_draft_unreadable,
			  // A History revert (or any other recorded change to the live
			  // sponsor) since the draft was started.
			  .draft_older = m_draft.has_value() &&
			                 m_revisions.latest_revision_id(entity_kind::sponsor, m_sponsor_id).value_or(0) !=
			                   m_draft->based_on_revision,
			  .just_saved     = m_just_saved,
			  .just_published = m_just_published,
			  .publisher      = publish_refusal(m_session, {}).empty(),
			  .may_delete     = true,
			  .preview_path   = preview_path(m_sponsor_id)};
		}

		void sponsor_editor_screen::build_title()
		{
			set_plain_text(m_title_text, m_base.name);
			add_state_pill(m_title_pills, m_live->published);
			if(m_draft.has_value())
			{
				add_pill(m_title_pills, "Draft", "draft");
			}
		}

		void sponsor_editor_screen::build_fields(Wt::WContainerWidget* parent)
		{
			const auto& sponsor = m_base;

			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-details");
			add_heading(group, "h3", "Sponsor details");

			auto* const form = group->addNew<Wt::WContainerWidget>();
			// A <div>, never a nested <form>: Wt's progressive-bootstrap fallback
			// already wraps the page body in one, and HTML5 forbids nesting.
			form->setStyleClass("admin-form sponsor-fields");

			m_name = add_form_field(form, "sponsor-name", "Name", std::make_unique<Wt::WLineEdit>(), true);
			m_name.control->setValueText(Wt::WString::fromUTF8(sponsor.name));

			const auto known = tier_index(sponsor.tier);
			m_tier_known     = known != std::string::npos;

			auto picker = std::make_unique<Wt::WComboBox>();
			if(!m_tier_known)
			{
				// The message goes ABOVE the picker, so a screen reader moving
				// through the form meets the explanation before the control it is
				// about.
				//
				// Reachable through ordinary use, not just a hand-edited database:
				// tier is free text in the schema, seed_loader.cpp never checks it
				// against this list, and tier-1 content seeds only once — so a typo
				// in content/sponsors.json cannot be fixed by correcting the JSON.
				auto* const notice = form->addNew<Wt::WText>();
				notice->setHtmlTagName("p");
				notice->setInline(false);
				notice->setStyleClass("field-help sponsor-unknown-tier");
				set_plain_text(notice,
				               "This sponsor's tier is not shown on the site. Choose one of the tiers below to fix "
				               "it. Its stored tier, '" +
				                 sponsor.tier + "', is left alone until you do.");

				// The picker's index is what form_state() reads back, so a tier
				// the site cannot render cannot simply be shown as the first
				// entry: editing the sponsor's URL alone would then rewrite its
				// tier to "Business", untouched and unasked. This entry is index
				// 0, is what the picker starts on, and form_state() treats it as
				// "leave the tier alone" — the same trick page_editor.cpp plays
				// for a section type outside the registry.
				picker->addItem(sponsor.tier.empty() ? std::string{"Keep this sponsor's blank tier"}
				                                     : "Keep unrecognized tier (" + sponsor.tier + ")");
			}

			// Straight off content::sponsor_tiers, which is the same array
			// sponsors_section.cpp iterates when it renders the public page. A
			// free-text field would make a tier typo a one-keystroke way to
			// remove a sponsor from the site with no error anywhere.
			for(const auto tier: content::sponsor_tiers)
			{
				picker->addItem(std::string{tier});
			}
			// An unrepresentable tier puts its own entry at index 0 and starts
			// there; form_state() undoes the offset.
			picker->setCurrentIndex(m_tier_known ? static_cast<int>(known) : 0);
			m_tier = add_form_field(form, "sponsor-tier", "Tier", std::move(picker), true);

			m_url = add_form_field(form, "sponsor-url", "Website", std::make_unique<Wt::WLineEdit>(), false);
			m_url.control->setValueText(Wt::WString::fromUTF8(sponsor.url));

			m_logo_asset_key = add_form_field(form, "sponsor-logo-asset-key", "Logo asset key",
			                                  std::make_unique<Wt::WLineEdit>(), false);
			// Before the button: its preview reads the field's value as it is
			// built.
			m_logo_asset_key.control->setValueText(Wt::WString::fromUTF8(sponsor.logo_asset_key));

			// What is chosen is placed: its alt text as used here, kept in
			// the draft as the sponsor's logo (drafts spec §4).
			add_choose_image_button(
			  form, *m_picker, m_ctx, m_logo_asset_key, "Logo for " + sponsor.name,
			  [this](const std::string& message) { announce(message); },
			  placement_hook{.where   = logo_where,
			                 .current = [this]() -> std::optional<placement>
			                 {
				                 const auto found = std::ranges::find(m_placements, logo_where, &placement::where);
				                 return found != m_placements.end() ? std::optional{*found} : std::nullopt;
			                 },
			                 .placed = [this](const placement& made, const picker_review&)
			                 {
				                 std::erase_if(m_placements, [](const placement& p) { return p.where == logo_where; });
				                 m_placements.push_back(made);
				                 show_logo_fields(made.key, &made);
				                 return true;
			                 }});

			m_logo_place_box = form->addNew<Wt::WContainerWidget>();
			m_logo_place_box->setId("sponsor-logo-placement");
			m_logo_place_box->setStyleClass("placement-fields");
			m_logo_alt    = add_form_field(m_logo_place_box, "sponsor-logo-alt", "Alt text, as used here",
			                               std::make_unique<Wt::WLineEdit>(), false);
			m_logo_credit = add_form_field(m_logo_place_box, "sponsor-logo-credit", "Credit",
			                               std::make_unique<Wt::WLineEdit>(), false);
			m_logo_place_box->hide();
			const auto& key    = sponsor.logo_asset_key;
			const auto  placed = std::ranges::find_if(m_placements, [&](const placement& p)
			                                          { return p.where == logo_where && p.key == key; });
			const bool  coach  = may_edit_content(m_session);
			if(!key.empty() && (coach || drafter_visible_keys(m_ctx).contains(key)) &&
			   (placed != m_placements.end() || m_ctx.tray.find_by_key(key).has_value()))
			{
				show_logo_fields(key, placed != m_placements.end() ? &*placed : nullptr);
			}
			m_logo_asset_key.control->changed().connect(this, [this] { logo_key_changed(); });
			// A picked image changes the field on the server, which the
			// browser's own dirty marking never sees.
			m_logo_asset_key.control->changed().connect(this, [this] { m_frame->mark_dirty(); });

			m_sort_order =
			  add_form_field(form, "sponsor-sort-order", "Order within tier", std::make_unique<Wt::WLineEdit>(), false);
			// A native input attribute, so the field still constrains input with
			// JavaScript off.
			m_sort_order.control->setAttributeValue("type", "number");
			m_sort_order.control->setValueText(std::to_string(sponsor.sort_order));
		}

		sponsor_entry sponsor_editor_screen::form_state() const
		{
			sponsor_entry state = m_base;
			if(m_name.control == nullptr)
			{
				return state;
			}
			state.name           = trim(m_name.control->valueText().toUTF8());
			state.url            = trim(m_url.control->valueText().toUTF8());
			state.logo_asset_key = trim(m_logo_asset_key.control->valueText().toUTF8());
			state.sort_order     = parse_int(m_sort_order.control->valueText().toUTF8(), m_base.sort_order);

			// An unrepresentable tier's picker carries its own "keep it" entry
			// at index 0, so a real tier's index here is one lower. Leaving the
			// selection there keeps the tier as it is — which is the whole
			// point: opening an editor must never rewrite data as a side
			// effect, and a silent reset would move a sponsor into a tier
			// nobody chose while destroying the only evidence of what the typo
			// was.
			//
			// Checked rather than dereferenced: a control that is not a picker
			// leaves the tier alone, which is the same answer the sentinel
			// entry gives, rather than a SIGSEGV inside a Wt event handler.
			if(auto* const picker = dynamic_cast<Wt::WComboBox*>(m_tier.control); picker != nullptr)
			{
				const auto index  = picker->currentIndex();
				const auto chosen = m_tier_known ? index : index - 1;
				if(chosen >= 0 && static_cast<std::size_t>(chosen) < content::sponsor_tiers.size())
				{
					state.tier = std::string{content::sponsor_tiers.at(static_cast<std::size_t>(chosen))};
				}
			}
			return state;
		}

		bool sponsor_editor_screen::may_write_draft(const std::string& verb)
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
			if(!m_live.has_value() || !m_content.find_sponsor_by_id(m_sponsor_id).has_value())
			{
				report("This sponsor no longer exists, so nothing was " + verb + ".");
				load();
				build();
				return false;
			}
			return true;
		}

		bool sponsor_editor_screen::valid_fields(sponsor_entry& state, const std::string& refused)
		{
			clear_field_error(m_name);
			clear_field_error(m_url);
			if(state.name.empty())
			{
				set_field_error(m_name, "A sponsor needs a name.");
				report(refused + ": the sponsor needs a name.");
				return false;
			}
			// Stored only as a web address, or empty: the public page draws it
			// as the href of the sponsor's name, which Wt passes through as
			// written, so a javascript: one would run on this site's origin
			// when clicked. A bare "acme.com" is completed to https://, as
			// people write it. What the live sponsor already shows (a
			// NEEDS-INPUT marker, say) is kept as it is, as Publish keeps it.
			if(state.url == m_live->url)
			{
				return true;
			}
			const auto website = links::website_from(state.url);
			if(!website.has_value())
			{
				set_field_error(m_url, "Write the sponsor's website as an address, such as https://example.com.");
				report(refused + ": the sponsor's website is not a web address.");
				return false;
			}
			state.url = *website;
			return true;
		}

		bool sponsor_editor_screen::valid_logo(const sponsor_entry& state)
		{
			clear_field_error(m_logo_asset_key);
			const auto& key = state.logo_asset_key;
			if(key.empty())
			{
				return true;
			}
			// Not the drafter's choice: what the live sponsor shows, or what
			// the saved draft already holds (a coach put it in), is kept as it
			// is.
			if(!may_edit_content(m_session) && !drafter_visible_keys(m_ctx).contains(key))
			{
				const bool kept = m_live->logo_asset_key == key ||
				                  (m_draft.has_value() && !m_draft_unreadable && m_base.logo_asset_key == key);
				if(!kept)
				{
					set_field_error(m_logo_asset_key,
					                "That key is not one you can use here. Choose an image with Choose image….");
					report("The draft was not saved: the logo key is not one you can use.");
					return false;
				}
			}
			// A photo still in the tray goes on the site only with the alt
			// text its placement carries (drafts spec §4).
			if(m_ctx.tray.find_by_key(key).has_value())
			{
				const auto placements = placements_for(state);
				const auto placed     = std::ranges::find(placements, logo_where, &placement::where);
				if(placed == placements.end() || text::is_blank(placed->alt_text))
				{
					if(m_logo_place_box != nullptr && (m_logo_place_box->isHidden() || m_logo_place_key != key))
					{
						show_logo_fields(key, nullptr);
					}
					set_field_error(m_logo_asset_key,
					                "This photo is not on the site yet, so it needs alt text: say what it shows in "
					                "\"Alt text, as used here\".");
					report("The draft was not saved: the logo needs alt text.");
					return false;
				}
			}
			return true;
		}

		std::vector<placement> sponsor_editor_screen::placements_for(const sponsor_entry& state) const
		{
			// The logo's fields, when shown for the key the sponsor has.
			const bool typed = m_logo_place_box != nullptr && !m_logo_place_box->isHidden() &&
			                   !state.logo_asset_key.empty() && m_logo_place_key == state.logo_asset_key;
			const auto from_fields = [this](placement& p)
			{
				p.alt_text = trim(m_logo_alt.control->valueText().toUTF8());
				p.credit   = trim(m_logo_credit.control->valueText().toUTF8());
			};

			std::vector<placement> out;
			bool                   logo = false;
			for(const auto& p: m_placements)
			{
				if(p.where != logo_where)
				{
					out.push_back(p);
					continue;
				}
				// Only while the sponsor shows the key it was written for.
				if(p.key != state.logo_asset_key || logo)
				{
					continue;
				}
				auto kept = p;
				if(typed)
				{
					from_fields(kept);
				}
				out.push_back(std::move(kept));
				logo = true;
			}
			// Words typed for a key with no placement yet (a tray photo named
			// without the picker).
			if(!logo && typed)
			{
				placement made{.where     = logo_where,
				               .key       = state.logo_asset_key,
				               .from_tray = m_ctx.tray.find_by_key(state.logo_asset_key).has_value()};
				from_fields(made);
				out.push_back(std::move(made));
			}
			return out;
		}

		void sponsor_editor_screen::show_logo_fields(const std::string& key, const placement* with)
		{
			if(m_logo_place_box == nullptr)
			{
				return;
			}
			m_logo_place_key = key;
			m_logo_alt.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->alt_text : ""));
			m_logo_credit.control->setValueText(Wt::WString::fromUTF8(with != nullptr ? with->credit : ""));
			m_logo_place_box->show();
		}

		void sponsor_editor_screen::hide_logo_fields()
		{
			if(m_logo_place_box == nullptr)
			{
				return;
			}
			m_logo_place_key.clear();
			m_logo_place_box->hide();
		}

		void sponsor_editor_screen::logo_key_changed()
		{
			if(m_logo_place_box == nullptr)
			{
				return;
			}
			const auto key = trim(m_logo_asset_key.control->valueText().toUTF8());
			if(!key.empty() && key == m_logo_place_key && !m_logo_place_box->isHidden())
			{
				return;
			}
			const auto placed = std::ranges::find_if(m_placements, [&](const placement& p)
			                                         { return p.where == logo_where && p.key == key; });
			if(key.empty())
			{
				hide_logo_fields();
			}
			else if(placed != m_placements.end() &&
			        (may_edit_content(m_session) || drafter_visible_keys(m_ctx).contains(key)))
			{
				show_logo_fields(key, &*placed);
			}
			else if(m_ctx.tray.find_by_key(key).has_value())
			{
				show_logo_fields(key, nullptr);
			}
			else
			{
				hide_logo_fields();
			}
		}

		draft_save sponsor_editor_screen::write_draft(const sponsor_entry& state, std::vector<placement> placements)
		{
			draft_payload payload;
			payload.snapshot_json = to_json(state);
			payload.placements    = std::move(placements);
			// Version-checked: a draft someone else saved since this editor
			// loaded it is refused rather than overwritten.
			const auto expected = m_draft.has_value() ? std::optional<int>{m_draft->version} : std::nullopt;
			const auto based_on = m_draft.has_value()
			                        ? m_draft->based_on_revision
			                        : m_revisions.latest_revision_id(entity_kind::sponsor, m_sponsor_id).value_or(0);
			return m_drafts.save(entity_kind::sponsor, m_sponsor_id, payload, expected, m_session.user_id, based_on);
		}

		void sponsor_editor_screen::report_stale()
		{
			// The form is NOT rebuilt: the typing is the person's, and it is
			// still in front of them to copy.
			if(m_drafts.find(entity_kind::sponsor, m_sponsor_id).has_value())
			{
				report("Someone else saved this draft since you opened it. Your changes are still here; copy anything "
				       "you need, then reload.");
				return;
			}
			report("Someone else discarded this draft since you opened it. Your changes are still here; copy anything "
			       "you need, then reload.");
		}

		void sponsor_editor_screen::save_draft()
		{
			if(!may_write_draft("saved"))
			{
				return;
			}
			auto state = form_state();
			if(!valid_fields(state) || !valid_logo(state))
			{
				return;
			}
			switch(write_draft(state, placements_for(state)))
			{
			case draft_save::stale:
				report_stale();
				return;
			case draft_save::failed:
				report("The draft could not be saved. Try again in a moment.");
				return;
			case draft_save::saved:
				break;
			}
			rebuilt(true);
			announce("Saved.");
		}

		void sponsor_editor_screen::discard_draft(int version)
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
			// Tray photos the draft used stay in the tray. Version-checked: a
			// save that landed while the question was open is not thrown away
			// unseen.
			if(!m_drafts.discard(entity_kind::sponsor, m_sponsor_id, version) &&
			   m_drafts.find(entity_kind::sponsor, m_sponsor_id).has_value())
			{
				rebuilt(false);
				report("Someone saved this draft again, so it was not discarded.");
				return;
			}
			rebuilt(false);
			announce("Discarded the draft. This is the live sponsor.");
		}

		bool sponsor_editor_screen::may_publish(const std::string& verb)
		{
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
			if(!m_live.has_value() || !m_content.find_sponsor_by_id(m_sponsor_id).has_value())
			{
				report("This sponsor no longer exists, so nothing was " + verb + ".");
				load();
				build();
				return false;
			}
			return true;
		}

		void sponsor_editor_screen::start_publish()
		{
			if(!may_publish("published"))
			{
				return;
			}
			// Save & publish: what is typed goes into the draft first. The
			// server cannot see the browser's dirty mark, so it compares the
			// form with what it loaded — which is also how a browser without
			// JavaScript, whose Publish… is always enabled, gets the same.
			auto       state      = form_state();
			const auto placements = placements_for(state);
			const auto saved      = m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{};
			if(to_json(state) != to_json(m_base) || placements != saved)
			{
				if(!valid_fields(state, "Nothing was published") || !valid_logo(state))
				{
					return;
				}
				switch(write_draft(state, placements))
				{
				case draft_save::stale:
					report_stale();
					return;
				case draft_save::failed:
					report("The draft could not be saved, so nothing was published. Try again in a moment.");
					return;
				case draft_save::saved:
					break;
				}
				rebuilt(true);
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

			const auto preview = describe_sponsor_publish(m_ctx, m_sponsor_id);
			// What the question describes is what may be published: a draft
			// saved before the press, where there was none, is refused.
			const auto version = std::optional<int>{m_draft.has_value() ? m_draft->version : expect_no_draft};
			m_frame->ask({.title         = "Publish sponsor",
			              .question      = m_live->published
			                                 ? "Publish this draft? The sponsors page changes at once."
			                                 : "Publish this sponsor? It goes on the sponsors page at once.",
			              .confirm_label = "Publish",
			              .confirm_id    = "publish-confirm",
			              .action        = [this, version] { publish_now(version); },
			              .confirm_kind  = ui::button_kind::primary,
			              .details = [preview](Wt::WContainerWidget* host) { add_publish_details(host, preview); }});
		}

		void sponsor_editor_screen::publish_now(std::optional<int> draft_version)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			const auto result = publish_sponsor_draft(m_ctx, m_sponsor_id, {}, draft_version);
			switch(result.outcome)
			{
			case publish_outcome::published:
			case publish_outcome::albums_failed:
				load();
				m_just_saved     = false;
				m_just_published = result.outcome == publish_outcome::published;
				build();
				m_frame->mark_clean();
				if(result.outcome == publish_outcome::published)
				{
					announce(result.message);
				}
				else
				{
					report(result.message);
				}
				return;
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

		void sponsor_editor_screen::unpublish_now()
		{
			if(!may_publish("unpublished"))
			{
				return;
			}
			if(!unpublish_sponsor(m_ctx, m_sponsor_id))
			{
				report("The sponsor could not be taken off the site. It may be off it already; this shows it as it is "
				       "now.");
				load();
				build();
				return;
			}
			load();
			m_just_published = false;
			build();
			announce("Unpublished. The sponsor is off the sponsors page; it stays here, with its draft, and can be "
			         "published again.");
		}

		void sponsor_editor_screen::remove_sponsor()
		{
			// The actor's ROW, re-read here and nowhere earlier. A delete
			// cascades and the only way back is the revision this handler is
			// about to record, so the authority it runs on must come from the
			// database and not from the render that built the button. A
			// drafter never deletes.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			const auto current = m_content.find_sponsor_by_id(m_sponsor_id);
			if(!current.has_value())
			{
				report("This sponsor no longer exists.");
				load();
				build();
				return;
			}

			const auto summary = "Deleted the sponsor '" + current->name + "'";

			m_content.delete_sponsor(m_sponsor_id);
			m_revisions.record(entity_kind::sponsor, m_sponsor_id, to_json(*current), m_session.user_id, summary);
			// Its draft goes with it: nothing could ever publish it.
			m_drafts.discard(entity_kind::sponsor, m_sponsor_id);

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				m_frame->mark_clean();
				app->setInternalPath(std::string{path_for(screen::sponsors)}, true);
				return;
			}
			report(summary + ".");
			load();
			build();
		}
	} // namespace

	bool tier_is_renderable(const std::string& tier)
	{
		for(const auto known: content::sponsor_tiers)
		{
			if(known == tier)
			{
				return true;
			}
		}
		return false;
	}

	std::string describe_sponsor_change(const sponsor_entry& before, const sponsor_entry& after)
	{
		std::vector<std::string> changed;

		note_if_changed(changed, before.name, after.name, "name");
		if(before.tier != after.tier)
		{
			// Named with the destination, because a tier change is the one edit
			// on this form that decides whether the sponsor appears at all.
			changed.emplace_back("tier (now " + after.tier + ")");
		}
		note_if_changed(changed, before.url, after.url, "website");
		note_if_changed(changed, before.logo_asset_key, after.logo_asset_key, "logo");
		note_if_changed(changed, before.sort_order, after.sort_order, "order");

		return describe_changes(changed);
	}

	std::unique_ptr<Wt::WWidget> make_sponsor_list(const render_context& ctx)
	{
		return std::make_unique<sponsor_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_sponsor_editor(long long id, const render_context& ctx)
	{
		const auto sponsor = ctx.content.find_sponsor_by_id(id);
		if(!sponsor.has_value())
		{
			return nullptr;
		}
		return std::make_unique<sponsor_editor_screen>(*sponsor, ctx);
	}
} // namespace admin
