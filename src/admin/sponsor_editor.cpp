#include "sponsor_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <array>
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
#include "admin/draft_item_editor.hpp"
#include "admin/draft_publish.hpp"
#include "admin/image_picker.hpp"
#include "admin/list_move.hpp"
#include "admin/editor_anchors.hpp"
#include "admin/placed_image_field.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "admin/sponsor_order.hpp"
#include "content/section_types.hpp"
#include "links.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/focus.hpp"
#include "widgets/icons.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	// The editor's words: its title, its Publish… and Unpublish… questions
	// and its publish functions (draft_item_editor.hpp's item_editor_words).
	template<>
	const item_editor_words& item_words<sponsor_entry>()
	{
		static const item_editor_words words{.shell_title  = "Edit sponsor",
		                                     .publish_live = "Publish this draft? The sponsors page changes at once.",
		                                     .publish_new =
		                                       "Publish this sponsor? It goes on the sponsors page at once.",
		                                     .off_where   = "the sponsors page",
		                                     .unpublished = "Unpublished. The sponsor is off the sponsors page; it "
		                                                    "stays here, with its draft, and can be published again.",
		                                     .publish     = publish_sponsor_draft,
		                                     .unpublish   = unpublish_sponsor,
		                                     .describe    = describe_sponsor_publish};
		return words;
	}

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
		bool is_shown(const sponsor_entry& sponsor)
		{
			return sponsor.published && tier_is_renderable(sponsor.tier);
		}

		std::string shown_word(const sponsor_entry& sponsor)
		{
			if(!sponsor.published)
			{
				return "Not on site";
			}
			return tier_is_renderable(sponsor.tier) ? "Yes" : "No — tier not shown";
		}

		// ── The sponsors list ─────────────────────────────────────────────────
		//
		// One table per tier, each its own list (sponsors drag design, Part
		// 1): a coach drags a sponsor by its grip or presses Move up / Move
		// down within its tier, and the order is live at once, never in a
		// draft. A drafter moves only sponsors not on the site.

		class sponsor_list_screen: public admin_shell
		{
		public:
			explicit sponsor_list_screen(const render_context& ctx);

		private:
			void build();
			void create_sponsor();

			// Whether this session may move `sponsor`: a coach any sponsor, a
			// drafter only one not on the site (as the Pages list).
			bool may_move(const sponsor_entry& sponsor) const;
			// The one move, for a drop and the Move buttons alike: sponsor
			// `id` to 0-based place `index` of `drawn` (tier `tier`'s list as
			// drawn, counted with the sponsor taken out), checked against what
			// is stored now (list_order.hpp's place_in_list) under the content
			// write lock, the tier renumbered 1..N and History recorded
			// (run_list_move). `said` is the move's sentence, `focus` the
			// controls to focus after it, the first still drawn.
			void move_sponsor(const std::string& tier, long long id, std::size_t index,
			                  const std::vector<long long>&                                                     drawn,
			                  const std::function<std::string(const sponsor_entry&, std::size_t, std::size_t)>& said,
			                  const std::array<std::string, 3>&                                                 focus);
			void drop_sponsor(const std::string& tier, const std::string& sponsor, int index, const std::string& stamp);
			void add_move_buttons(Wt::WContainerWidget* cell, const sponsor_entry& sponsor,
			                      const std::vector<long long>& drawn, std::size_t at);

			// A reference to the store, never to the render_context: that struct
			// is a stack temporary that dies with the render, while these
			// handlers fire long afterwards.
			content_db&  m_content;
			draft_db&    m_drafts;
			revision_db& m_revisions;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		sponsor_list_screen::sponsor_list_screen(const render_context& ctx):
		  admin_shell{screen::sponsors, "Sponsors", access_of(ctx.session)},
		  m_content{ctx.content},
		  m_drafts{ctx.drafts},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out}
		{
			attach_status("sponsor-list-summary", /*with_live_region=*/false);
			// What a grip does, named by each grip's aria-describedby: with
			// scripts only, as the grips are.
			body()->addNew<ui::scripted_slot>(
			  [](Wt::WContainerWidget* slot) {
				  ui::add_paragraph(slot, "Drag to move it within its tier, or press Space or Enter, then the arrow keys.",
				                    "visually-hidden")
				    ->setId("sponsors-grip-help");
			  },
			  [](Wt::WContainerWidget*) {});
			m_body = body()->addNew<Wt::WContainerWidget>();
			// Outside m_body, which build() clears: built once with the screen.
			body()->addNew<sponsors_drop_bridge>()->dropped().connect(
			  this, [this](const std::string& tier, const std::string& sponsor, int index, const std::string& stamp) {
				  drop_sponsor(tier, sponsor, index, stamp);
			  });
			build();
		}

		bool sponsor_list_screen::may_move(const sponsor_entry& sponsor) const
		{
			if(content_write_refusal(m_session, {}).empty())
			{
				return true;
			}
			return draft_write_refusal(m_session, {}).empty() && !sponsor.published;
		}

		void sponsor_list_screen::move_sponsor(
		  const std::string& tier, long long id, std::size_t index, const std::vector<long long>& drawn,
		  const std::function<std::string(const sponsor_entry&, std::size_t, std::size_t)>& said,
		  const std::array<std::string, 3>&                                                 focus)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			status().clear();
			if(const auto refusal = draft_write_refusal(m_session, "moved"); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			using outcome = list_move_outcome;
			std::optional<sponsor_entry> moved;
			std::size_t                  position = 0;
			std::size_t                  count    = 0;
			// Where the move puts the sponsor in its tier as stored now. A
			// sponsor whose tier changed since the list was drawn is in
			// another list now: stale.
			const auto plan = [&]() -> list_move_plan {
				const auto             all     = m_content.load_sponsors_all();
				const auto             sponsor = std::ranges::find(all, id, &sponsor_entry::id);
				std::vector<long long> current;
				for(const auto& other: all)
				{
					if(other.tier == tier)
					{
						current.push_back(other.id);
					}
				}
				if(sponsor != all.end() && !may_move(*sponsor))
				{
					return {outcome::live, {}};
				}
				const auto placed =
				  sponsor == all.end() || sponsor->tier != tier ? std::nullopt : place_in_list(current, drawn, id, index);
				if(!placed.has_value())
				{
					return {outcome::stale, {}};
				}
				moved    = *sponsor;
				count    = placed->size();
				position = static_cast<std::size_t>(std::ranges::find(*placed, id) - placed->begin()) + 1;
				if(*placed == current)
				{
					return {outcome::unchanged, {}};
				}
				return {outcome::moved, *placed};
			};
			const auto result = run_list_move(
			  m_content, m_revisions,
			  {.kind     = entity_kind::sponsor,
			   .id       = id,
			   .actor    = m_session.user_id,
			   .summary  = sponsor_reorder_summary,
			   .what     = "the sponsors",
			   .plan     = plan,
			   .snapshot = [&]() -> std::optional<std::string> {
				   const auto now = m_content.find_sponsor_by_id(id);
				   if(!now.has_value())
				   {
					   return std::nullopt;
				   }
				   return to_json(*now);
			   },
			   .write = [&](const std::vector<long long>& order) { return m_content.reorder_sponsors(tier, order); }});

			build();
			switch(result)
			{
			case outcome::stale:
				report(stale_list_sentence);
				return;
			case outcome::live:
				report(live_sponsor_move_sentence);
				return;
			case outcome::failed:
				report(order_not_saved_sentence);
				return;
			case outcome::unchanged:
				// Dropped back where it was: nothing written and nothing said,
				// the focus kept on what moved it.
				ui::focus_in_place({focus[0], focus[1], focus[2]});
				return;
			case outcome::moved:
				ui::focus_in_place({focus[0], focus[1], focus[2]});
				announce(said(*moved, position, count));
				return;
			}
		}

		void sponsor_list_screen::drop_sponsor(const std::string& tier, const std::string& sponsor, int index,
		                                       const std::string& stamp)
		{
			const auto id    = parse_list_stamp(sponsor);
			const auto drawn = parse_list_stamp(stamp);
			if(!id.has_value() || id->size() != 1 || !drawn.has_value() || index < 0)
			{
				// Not what sponsors_drag.js sends: redrawn, the outline gone,
				// and the focus on the page's heading rather than wherever Wt
				// puts it.
				if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
				{
					return;
				}
				build();
				ui::focus_heading_in_place("main-content");
				return;
			}
			const auto key = std::to_string(id->front());
			move_sponsor(tier, id->front(), static_cast<std::size_t>(index), *drawn,
			             [tier](const sponsor_entry& moved, std::size_t position, std::size_t count) {
				             return sponsor_moved_sentence(moved.name, position, count, tier);
			             },
			             {"sponsors-grip-" + key, "sponsors-link-" + key, ""});
		}

		void sponsor_list_screen::add_move_buttons(Wt::WContainerWidget* cell, const sponsor_entry& sponsor,
		                                           const std::vector<long long>& drawn, std::size_t at)
		{
			const auto  key   = std::to_string(sponsor.id);
			auto* const stack = cell->addNew<Wt::WContainerWidget>();
			stack->setStyleClass("sponsors-move-stack");
			for(const bool up: {true, false})
			{
				auto* const button =
				  ui::add_icon_button(stack, up ? ui::icon::chevron_up : ui::icon::chevron_down,
				                      "Move " + sponsor.name + (up ? " up" : " down"), up ? "Move up" : "Move down");
				button->setId((up ? "sponsors-up-" : "sponsors-down-") + key);
				// add_icon_button's type="button" posts nothing in a page
				// without JavaScript, where these post.
				button->setAttributeValue("type", "submit");
				const bool at_end = up ? at == 0 : at + 1 == drawn.size();
				button->setDisabled(at_end);
				if(at_end)
				{
					continue;
				}
				// One step in the tier as drawn: before the sponsor drawn
				// above it, or after the one drawn below.
				const auto to = up ? at - 1 : at + 1;
				button->clicked().connect([this, tier = sponsor.tier, id = sponsor.id, to, drawn, up, key] {
					const auto same  = std::string{up ? "sponsors-up-" : "sponsors-down-"} + key;
					const auto other = std::string{up ? "sponsors-down-" : "sponsors-up-"} + key;
					move_sponsor(tier, id, to, drawn,
					             [up](const sponsor_entry& moved, std::size_t, std::size_t) {
						             return sponsor_stepped_sentence(moved.name, up);
					             },
					             // The same button, or at an end the other one.
					             {to == 0 || to + 1 == drawn.size() ? other : same, same, "sponsors-link-" + key});
				});
			}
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
			sponsor_entry created;
			created.name = "Untitled sponsor";
			// The first registry entry, not a hardcoded "Business": that array is
			// the only list of tiers that exists, and a default naming a tier
			// removed from it would create a sponsor that renders nowhere.
			created.tier = std::string{content::sponsor_tiers.front()};
			// Last in its tier, as update_sponsor places a sponsor moved into
			// one (content_db::sponsor_order_for): the order is per tier.
			int highest_order = 0;
			for(const auto& sponsor: m_content.load_sponsors_by_tier(created.tier, false))
			{
				highest_order = std::max(highest_order, sponsor.sort_order);
			}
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

			ui::add_paragraph(m_body, std::string{sponsor_order_note}, "sponsors-order-note")
			  ->setId("sponsors-order-note");

			const auto               sponsors = m_content.load_sponsors_all();
			std::vector<std::string> tiers;
			for(const auto& sponsor: sponsors)
			{
				tiers.push_back(sponsor.tier);
			}

			for(const auto& table: sponsor_tables(tiers))
			{
				std::vector<const sponsor_entry*> in_tier;
				std::vector<long long>            drawn;
				for(const auto& sponsor: sponsors)
				{
					if(sponsor.tier == table.tier)
					{
						in_tier.push_back(&sponsor);
						drawn.push_back(sponsor.id);
					}
				}

				// Named by the tier, as the public page heads it (a blank
				// tier still needs a name to be found by): an h2 under the
				// screen's h1, so the tiers can be reached by heading.
				const std::string name = table.tier.empty() ? std::string{"(blank tier)"} : table.tier;
				ui::add_heading(m_body, "h2", name)->setId(table.id + "-heading");

				// The list sponsors_drag.js drops into: its tier and the order
				// it was drawn in, which a move is checked against.
				auto* const list = m_body->addNew<Wt::WContainerWidget>();
				list->setId(table.id);
				list->setStyleClass("sponsors-admin-list");
				list->setAttributeValue("data-sponsors-list", "true");
				list->setAttributeValue("data-sponsors-tier", Wt::WString::fromUTF8(table.tier));
				list->setAttributeValue("data-sponsors-build", list_stamp(drawn));

				Wt::WContainerWidget* header_row = nullptr;
				// The table keeps its caption, the same name, hidden beneath
				// the visible heading: the table and its scroll region stay named.
				auto* const rows = ui::add_scrolling_table(list, name, &header_row);
				dynamic_cast<Wt::WContainerWidget*>(rows->parent())->widget(0)->setStyleClass("visually-hidden");
				// The grips' column: named, but only for a screen reader.
				ui::add_header_cell(header_row, "Move")->setStyleClass("visually-hidden");
				for(const auto* const label: {"Name", "On the site", "Order"})
				{
					ui::add_header_cell(header_row, label);
				}

				for(std::size_t at = 0; at < in_tier.size(); ++at)
				{
					const auto& sponsor = *in_tier[at];
					const auto  key     = std::to_string(sponsor.id);
					const bool  movable = may_move(sponsor);
					auto* const row     = rows->addNew<Wt::WContainerWidget>();
					row->setHtmlTagName("tr");
					row->setId("sponsors-row-" + key);
					row->setAttributeValue("data-sponsor-id", key);

					// The grip, in a cell of its own: with scripts only,
					// sponsors_drag.js lifting the row by it (a pointer, or
					// Space or Enter); without scripts the cell is empty and
					// the moves post.
					auto* const grip_cell = ui::add_data_cell(row, "sponsors-admin-grip");
					if(movable)
					{
						grip_cell->addNew<ui::scripted_slot>(
						  [key, name = sponsor.name](Wt::WContainerWidget* slot) {
							  slot->setStyleClass("sponsors-grip-slot");
							  auto* const grip = ui::add_icon_button(slot, ui::icon::grip_vertical, "Move " + name);
							  grip->setId("sponsors-grip-" + key);
							  grip->setAttributeValue("data-sponsors-grip", "true");
							  grip->setAttributeValue("aria-describedby", "sponsors-grip-help");
						  },
						  [](Wt::WContainerWidget*) {});
					}

					auto* const name_cell = row->addNew<Wt::WContainerWidget>();
					name_cell->setHtmlTagName("td");
					name_cell->setStyleClass("sponsor-row-name");

					auto* const link = name_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(sponsor.id)));
					// Format before text: a sponsor name is person-typed.
					set_plain_text(link, sponsor.name);
					link->setId("sponsors-link-" + key);
					// The visible text stays inside the accessible name, as WCAG
					// 2.5.3 requires; without the rest of the sentence every row's
					// link says nothing about what following it does.
					link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + sponsor.name));

					// The column exists because a mistyped tier is otherwise
					// invisible from every screen at once: the sponsor is absent
					// from the public page and indistinguishable on this one. The
					// style class beside the word is decoration only.
					add_cell(row,
					         shown_word(sponsor) +
					           (m_drafts.find(entity_kind::sponsor, sponsor.id).has_value() ? ", with a draft" : ""),
					         is_shown(sponsor) ? "state state-published" : "state state-draft");

					auto* const order = ui::add_data_cell(row, "sponsors-admin-order");
					if(movable)
					{
						add_move_buttons(order, sponsor, drawn, at);
					}
				}
			}
		}

		// ── One sponsor's editor ──────────────────────────────────────────────

		// A sponsor on drafts: draft_item_editor's lifecycle, with the
		// sponsor's fields (its tier among them, never its order) and its logo placed
		// through placed_image_field.
		class sponsor_editor_screen final: public draft_item_editor<sponsor_entry>
		{
		public:
			sponsor_editor_screen(const sponsor_entry& sponsor, const render_context& ctx);

		private:
			void                   reset_fields() override;
			void                   build_fields(Wt::WContainerWidget* parent) override;
			sponsor_entry          form_state() const override;
			std::vector<placement> form_placements(const sponsor_entry& state) const override;
			bool                   valid(sponsor_entry& state, const std::string& refused) override;
			void                   mark_image(const sponsor_entry& state, const draft_field_mark& mark) override
			{
				m_logo.mark(state.logo_asset_key, mark);
			}

			// False when the form's tier is not one of the three the site
			// renders. The picker then carries an extra "keep it" entry at
			// index 0, and form_state() shifts by one and keeps the tier as
			// it is while that entry is still selected.
			bool m_tier_known{true};

			form_field         m_name;
			form_field         m_tier;
			form_field         m_url;
			form_field         m_logo_asset_key;
			placed_image_field m_logo;
		};

		sponsor_editor_screen::sponsor_editor_screen(const sponsor_entry& sponsor, const render_context& ctx):
		  draft_item_editor{sponsor.id, ctx, item_words<sponsor_entry>()},
		  m_logo{placed_image_words{.where = std::string{traits::image_where}}, m_ctx, m_placements}
		{
			read_saved();
			build();
		}

		void sponsor_editor_screen::reset_fields()
		{
			m_name = m_tier = m_url = m_logo_asset_key = {};
			m_logo.reset();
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

			// The logo's field and its placement in one block, the spot a
			// Used in link lands on (editor_anchors.hpp).
			auto* const logo = form->addNew<Wt::WContainerWidget>();
			logo->setId(std::string{sponsor_logo_anchor});
			m_logo_asset_key =
			  add_form_field(logo, "sponsor-logo-asset-key", "Logo asset key", std::make_unique<Wt::WLineEdit>(), false);
			// Before the button: its preview reads the field's value as it is
			// built.
			m_logo_asset_key.control->setValueText(Wt::WString::fromUTF8(sponsor.logo_asset_key));
			m_logo.build(
			  logo, *m_picker, m_logo_asset_key, "Logo for " + sponsor.name,
			  [this](const std::string& message, const std::string& note) { announce(message, note); },
			  [this] { m_frame->recheck_dirty(); }, [this] { m_frame->mark_dirty(); });
			// No order field: the order within a tier is set on the Sponsors
			// list, live at once, and never in a draft (to_draft_json).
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

		std::vector<placement> sponsor_editor_screen::form_placements(const sponsor_entry& state) const
		{
			return m_logo.placements_for(state.logo_asset_key);
		}

		bool sponsor_editor_screen::valid(sponsor_entry& state, const std::string& refused)
		{
			// Save draft's checks are item_draft_refusal's; this marks the
			// field each answer is about. The logo's own error is cleared
			// only once the check reaches it, as it always was.
			const auto refusal = draft_check(state);
			clear_field_error(m_name);
			clear_field_error(m_url);
			const auto* const mark = refusal.marks.empty() ? nullptr : &refusal.marks.front();
			if(!refusal || (mark != nullptr && mark->field == draft_field::image))
			{
				m_logo.clear_error();
			}
			if(!refusal)
			{
				// A bare domain is completed to https://, as it is saved.
				complete_item_draft(state, draft_base());
				return true;
			}
			if(mark != nullptr)
			{
				switch(mark->field)
				{
				case draft_field::name:
					set_field_error(m_name, mark->message);
					break;
				case draft_field::url:
					set_field_error(m_url, mark->message);
					break;
				case draft_field::image:
					m_logo.mark(state.logo_asset_key, *mark);
					break;
				default:
					break;
				}
			}
			report(refusal.led(refused));
			return false;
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

	std::string describe_sponsor_change(const sponsor_entry& before, const sponsor_entry& after,
	                                    const std::vector<std::string>& also)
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

		changed.insert(changed.end(), also.begin(), also.end());
		return describe_changes(changed);
	}

	sponsors_drop_bridge::sponsors_drop_bridge()
	{
		setId("sponsors-drop-bridge");
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_drop_function();
		}
	}

	void sponsors_drop_bridge::define_drop_function()
	{
		Wt::WApplication::instance()->doJavaScript("window.ntrSponsorsDrop=function(t,s,i,b){" +
		                                           m_drop.createCall({"t", "s", "i", "b"}) + "};");
	}

	void sponsors_drop_bridge::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_drop_function();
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
