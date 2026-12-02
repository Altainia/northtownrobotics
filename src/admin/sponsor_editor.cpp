#include "sponsor_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
#include <format>
#include <ranges>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/entity_snapshot.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "content/section_types.hpp"
#include "links.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/dirty_form.hpp"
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
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		sponsor_list_screen::sponsor_list_screen(const render_context& ctx):
		  admin_shell{screen::sponsors, "Sponsors"},
		  m_content{ctx.content},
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
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "created"); !refusal.empty())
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
				         shown_word(sponsor),
				         is_shown(sponsor) ? "state state-published" : "state state-draft");
			}
		}

		// ── One sponsor's editor ──────────────────────────────────────────────

		class sponsor_editor_screen: public admin_shell
		{
		public:
			sponsor_editor_screen(const sponsor_entry& sponsor, const render_context& ctx);

		private:
			void build();
			void save();
			void remove_sponsor();

			content_db&           m_content;
			revision_db&          m_revisions;
			auth::user_db&        m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. remove_sponsor() needs it because a delete
			// pressed by an account that has since been REMOVED must end the
			// session rather than merely refuse the press — see revocation.hpp.
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_sponsor_id{0};
			// False when the stored tier is not one of the three the site
			// renders. The picker then carries an extra "keep it" entry at index
			// 0, and save() shifts by one and writes no tier at all while that
			// entry is still selected.
			bool      m_tier_known{true};

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_body{nullptr};

			form_field m_name;
			form_field m_tier;
			form_field m_url;
			form_field m_logo_asset_key;
			form_field m_sort_order;

			// A COPY of the context, for media_editor_screen's m_ctx reason:
			// the image picker's handlers fire long after the render that
			// built this screen has returned.
			render_context    m_ctx;
			// One picker for every image-key field here, outside m_body,
			// which build() clears.
			ui::modal_dialog* m_picker{nullptr};
			// True for the build() that follows a successful save: Save then
			// reads "Saved ✓" until the next change.
			bool m_just_saved{false};
		};

		sponsor_editor_screen::sponsor_editor_screen(const sponsor_entry& sponsor, const render_context& ctx):
		  admin_shell{screen::sponsors, "Edit sponsor"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_sponsor_id{sponsor.id},
		  m_ctx{ctx}
		{
			// Left empty here and filled by build(): setting it in both places
			// would mean the second call always ran against an already-Plain
			// widget, which masks a reversed format/text ordering in the first.
			m_title_text = add_heading(body(), "h2", "", "admin-entity-title");

			attach_status("sponsor-editor-summary");

			m_body   = body()->addNew<Wt::WContainerWidget>();
			m_picker = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			build();
		}

		void sponsor_editor_screen::build()
		{
			m_body->clear();

			const auto sponsor = m_content.find_sponsor_by_id(m_sponsor_id);
			if(!sponsor.has_value())
			{
				add_paragraph(m_body, "This sponsor no longer exists.");
				return;
			}

			set_plain_text(m_title_text, sponsor->name);

			add_heading(m_body, "h3", "Sponsor details");

			auto* const form = m_body->addNew<Wt::WContainerWidget>();
			// A <div>, never a nested <form>: Wt's progressive-bootstrap fallback
			// already wraps the page body in one, and HTML5 forbids nesting.
			form->setStyleClass("admin-form sponsor-fields");
			ui::track_dirty(form, "sponsor-form");

			m_name = add_form_field(form, "sponsor-name", "Name", std::make_unique<Wt::WLineEdit>(), true);
			m_name.control->setValueText(Wt::WString::fromUTF8(sponsor->name));

			const auto known = tier_index(sponsor->tier);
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
				                 sponsor->tier + "', is left alone until you do.");

				// The picker's index is what save() writes back, so a tier the
				// site cannot render cannot simply be shown as the first entry:
				// editing the sponsor's URL alone would then rewrite its tier to
				// "Business", untouched and unasked. This entry is index 0, is
				// what the picker starts on, and save() treats it as "leave the
				// tier alone" — the same trick page_editor.cpp plays for a
				// section type outside the registry.
				picker->addItem(sponsor->tier.empty() ? std::string{"Keep this sponsor's blank tier"}
				                                      : "Keep unrecognized tier (" + sponsor->tier + ")");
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
			// there; save() undoes the offset.
			picker->setCurrentIndex(m_tier_known ? static_cast<int>(known) : 0);
			m_tier = add_form_field(form, "sponsor-tier", "Tier", std::move(picker), true);

			m_url = add_form_field(form, "sponsor-url", "Website", std::make_unique<Wt::WLineEdit>(), false);
			m_url.control->setValueText(Wt::WString::fromUTF8(sponsor->url));

			m_logo_asset_key = add_form_field(form, "sponsor-logo-asset-key", "Logo asset key",
			                                  std::make_unique<Wt::WLineEdit>(), false);
			m_logo_asset_key.control->setValueText(Wt::WString::fromUTF8(sponsor->logo_asset_key));
			m_logo_asset_key.control->changed().connect(this, [] { ui::mark_changed("sponsor-form"); });
			add_choose_image_button(form, *m_picker, m_ctx, m_logo_asset_key, "Logo for " + sponsor->name,
			                        [this](const std::string& message) { announce(message); });

			m_sort_order =
			  add_form_field(form, "sponsor-sort-order", "Order within tier", std::make_unique<Wt::WLineEdit>(), false);
			// A native input attribute, so the field still constrains input with
			// JavaScript off.
			m_sort_order.control->setAttributeValue("type", "number");
			m_sort_order.control->setValueText(std::to_string(sponsor->sort_order));

			auto* const actions = m_body->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const save_button = ui::add_button(actions, "Save", ui::button_kind::primary, "save-sponsor");
			ui::follow_dirty(save_button, "sponsor-form", "Save", "sponsor-editor-summary", m_just_saved);
			m_just_saved = false;
			save_button->clicked().connect([this] { save(); });

			// Not offered at all to a session that may no longer edit this
			// site's content. handle_path refreshes the session before every
			// internal navigation, so this reads the account's CURRENT
			// authority rather than whatever it held when the tab was opened
			// — and remove_sponsor() re-reads the row itself for the press that
			// beats the next navigation to it.
			if(!may_edit_content(m_session))
			{
				return;
			}

			auto* const delete_button = ui::add_button(actions, "Delete sponsor", ui::button_kind::destructive, "delete-sponsor");
			delete_button->clicked().connect([this] { remove_sponsor(); });
		}

		void sponsor_editor_screen::save()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "saved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			clear_field_error(m_name);
			clear_field_error(m_url);

			const auto current = m_content.find_sponsor_by_id(m_sponsor_id);
			if(!current.has_value())
			{
				report("This sponsor no longer exists, so nothing was saved.");
				build();
				return;
			}

			const auto name = trim(m_name.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(m_name, "A sponsor needs a name.");
				report("The sponsor was not saved: it needs a name.");
				return;
			}

			// Stored only as a web address, or empty: the public page draws it as
			// the href of the sponsor's name, which Wt passes through as written,
			// so a javascript: one would run on this site's origin when clicked.
			// A bare "acme.com" is completed to https://, as people write it.
			const auto website = links::website_from(m_url.control->valueText().toUTF8());
			if(!website.has_value())
			{
				set_field_error(m_url, "Write the sponsor's website as an address, such as https://example.com.");
				report("The sponsor was not saved: its website is not a web address.");
				return;
			}

			// Snapshot BEFORE the write, so the revision holds what the sponsor
			// used to be rather than a copy of what it has become.
			const sponsor_entry before = *current;

			sponsor_entry updated = before;
			updated.name          = name;
			updated.url           = *website;
			updated.logo_asset_key = trim(m_logo_asset_key.control->valueText().toUTF8());
			updated.sort_order     = parse_int(m_sort_order.control->valueText().toUTF8(), before.sort_order);

			// An unrepresentable tier's picker carries its own "keep it" entry at
			// index 0, so a real tier's index here is one lower. Leaving the
			// selection there writes no tier at all — which is the whole point:
			// opening an editor must never rewrite data as a side effect, and a
			// silent reset would move a sponsor into a tier nobody chose while
			// destroying the only evidence of what the typo was.
			//
			// Checked rather than dereferenced. Unreachable while build() is the
			// only thing that fills m_tier, but a null here is a SIGSEGV inside a
			// Wt event handler rather than an exception — this branch has already
			// seen exactly that, when a mutation swapped the picker for a line
			// edit. A control that is not a picker leaves the tier alone, which is
			// the same answer the sentinel entry gives.
			if(auto* const picker = dynamic_cast<Wt::WComboBox*>(m_tier.control); picker != nullptr)
			{
				const auto index  = picker->currentIndex();
				const auto chosen = m_tier_known ? index : index - 1;
				if(chosen >= 0 && static_cast<std::size_t>(chosen) < content::sponsor_tiers.size())
				{
					updated.tier = std::string{content::sponsor_tiers.at(static_cast<std::size_t>(chosen))};
				}
			}

			if(!m_content.update_sponsor(updated))
			{
				report("This sponsor no longer exists, so nothing was saved.");
				build();
				return;
			}

			const auto summary = describe_sponsor_change(before, updated);
			// Outside any transaction_scope, and none is opened: this is a single
			// content_db write, already atomic, and revision_db is a separate
			// connection that would block on a lock this thread held.
			m_revisions.record(entity_kind::sponsor, m_sponsor_id, to_json(before), m_session.user_id, summary);

			announce("Saved. " + summary);
			m_just_saved = true;
			build();
		}

		void sponsor_editor_screen::remove_sponsor()
		{
			// The actor's ROW, re-read here and nowhere earlier. A delete
			// cascades and the only way back is the revision this handler is
			// about to record, so the authority it runs on must come from the
			// database and not from the render that built the button.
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
				build();
				return;
			}

			const auto summary = "Deleted the sponsor '" + current->name + "'";

			m_content.delete_sponsor(m_sponsor_id);
			m_revisions.record(entity_kind::sponsor, m_sponsor_id, to_json(*current), m_session.user_id, summary);

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(std::string{paths::admin_path} + "/sponsors", true);
				return;
			}
			report(summary + ".");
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
