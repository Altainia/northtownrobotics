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
#include "admin/draft_item_editor.hpp"
#include "admin/draft_publish.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_anchors.hpp"
#include "admin/placed_image_field.hpp"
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
			content_db& m_content;
			draft_db&   m_drafts;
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
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out}
		{
			attach_status("sponsor-list-summary", /*with_live_region=*/false);
			m_body = body()->addNew<Wt::WContainerWidget>();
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

				auto* const link = name_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(sponsor.id)));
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

		// A sponsor on drafts: draft_item_editor's lifecycle, with the
		// sponsor's fields (tier and order among them) and its logo placed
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
			form_field         m_sort_order;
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
			m_name = m_tier = m_url = m_logo_asset_key = m_sort_order = {};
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
		note_if_changed(changed, before.sort_order, after.sort_order, "order");

		changed.insert(changed.end(), also.begin(), also.end());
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
