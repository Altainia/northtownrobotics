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
#include <array>
#include <format>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <string_view>
#include <string>
#include <vector>

#include "admin/editor_anchors.hpp"
#include "admin/admin_shell.hpp"
#include "admin/album_draft_editor.hpp"
#include "admin/album_state.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_changes_view.hpp"
#include "admin/draft_db.hpp"
#include "admin/draft_editor_frame.hpp"
#include "admin/draft_publish.hpp"
#include "admin/draft_publish_steps.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "admin/page_order.hpp"
#include "admin/placed_image_field.hpp"
#include "admin/revision_db.hpp"
#include "admin/review_flow.hpp"
#include "admin/revocation.hpp"
#include "admin/section_list.hpp"
#include "attendance/team_clock.hpp"
#include "auth/user_db.hpp"
#include "content/gallery_display.hpp"
#include "content/section_types.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_field.hpp"
#include "widgets/icons.hpp"
#include "widgets/md_editor.hpp"
#include "media/media_store.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/page_link.hpp"
#include "widgets/nav_model.hpp"
#include "widgets/ui_text.hpp"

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

	std::string page_publish_question(bool live)
	{
		return live ? "Publish this draft? The live page changes at once."
		            : "Publish this page? It goes on the site at once.";
	}

	namespace
	{
		// The id of the editor's form: what form_dirty.js marks dirty and
		// what every control it relabels names (data-dirty-for).
		const std::string form_id = "page-editor-form";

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
		// A section's block id, and its fields' prefix: the anchor a Used in
		// link lands on (editor_anchors.hpp).
		std::string section_prefix(long long id)
		{
			return section_anchor(id);
		}

		// A section's id from its address spelling ("12", or "new-1" for id
		// -1); 0 for anything else.
		long long section_id_of(std::string_view section)
		{
			constexpr std::string_view added = "new-";
			return section.starts_with(added) ? -static_cast<long long>(parse_int(section.substr(added.size()), 0))
			                                  : static_cast<long long>(parse_int(section, 0));
		}

		// The site's address as a person reads it: NORTHTOWN_SITE_URL less its
		// scheme and any trailing slash ("northtownrobotics.com").
		std::string site_address(std::string_view site_url)
		{
			auto address = text::trim(site_url);
			for(const std::string_view scheme: {"https://", "http://"})
			{
				if(text::istarts_with(address, scheme))
				{
					address.remove_prefix(scheme.size());
					break;
				}
			}
			while(!address.empty() && address.back() == '/')
			{
				address.remove_suffix(1);
			}
			return std::string{address};
		}

		// Every button inside `root` that already posts also runs `then` when
		// pressed, after its own handler. A button answered in the browser
		// alone (the Markdown toolbar and tabs, a help button) is left alone,
		// so it still makes no round trip.
		void open_on_press(Wt::WWidget* root, const std::function<void()>& then)
		{
			if(auto* const button = dynamic_cast<Wt::WPushButton*>(root);
			   button != nullptr && button->clicked().isConnected())
			{
				button->clicked().connect(then);
			}
			for(auto* const child: root->children())
			{
				if(child != nullptr)
				{
					open_on_press(child, then);
				}
			}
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

			// Whether this session may move `page`: a coach any page, a
			// drafter only one not on the site (toasts and drag batch §6).
			bool may_move(const page_entry& page) const;
			// The one move, for a drop and the Move buttons alike: page `id`
			// to 0-based place `index` of `drawn` (the list as drawn, counted
			// with the page taken out), checked against what is stored now
			// (page_order.hpp's place_page) under the content write lock,
			// every page renumbered 1..N, History recorded and the menu rebuilt.
			// `said` is the move's sentence, `focus` the controls to focus after
			// it, the first still drawn.
			void move_page(long long id, std::size_t index, const std::vector<long long>& drawn,
			               const std::function<std::string(const page_entry&, std::size_t, std::size_t)>& said,
			               const std::array<std::string, 3>&                                              focus);
			void drop_page(const std::string& page, int index, const std::string& build);
			void add_move_buttons(Wt::WContainerWidget* cell, const page_entry& page, std::size_t at);

			// References, never the render_context itself: that struct is built
			// on the stack by the page controller and lives only for the
			// duration of the render, while these handlers fire long after it
			// has gone. The databases outlive the application session.
			content_db&  m_content;
			draft_db&    m_drafts;
			revision_db& m_revisions;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			// The main navigation's rebuild, after a move.
			std::function<void()> m_on_nav_changed;
			Wt::WContainerWidget* m_body{nullptr};
			// Every page's id in the order build() drew them.
			std::vector<long long> m_drawn;
		};

		page_list_screen::page_list_screen(const render_context& ctx):
		  admin_shell{screen::pages, "Pages", access_of(ctx.session)},
		  m_content{ctx.content},
		  m_drafts{ctx.drafts},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out},
		  m_on_nav_changed{ctx.on_nav_changed}
		{
			// Outside m_body on purpose: build() clears m_body, and a message
			// about what just happened must survive the rebuild that happened
			// because of it.
			attach_status("page-list-summary", /*with_live_region=*/false);
			// What a grip does, named by each grip's aria-describedby: with
			// scripts only, as the grips are.
			body()->addNew<ui::scripted_slot>(
			  [](Wt::WContainerWidget* slot) {
				  ui::add_paragraph(slot, "Drag to move it, or press Space or Enter, then the arrow keys.",
				                    "visually-hidden")
				    ->setId("pages-grip-help");
			  },
			  [](Wt::WContainerWidget*) {});
			m_body = body()->addNew<Wt::WContainerWidget>();
			// Outside m_body, which build() clears: built once with the screen.
			body()->addNew<pages_drop_bridge>()->dropped().connect(
			  this,
			  [this](const std::string& page, int index, const std::string& stamp) { drop_page(page, index, stamp); });
			build();
		}

		bool page_list_screen::may_move(const page_entry& page) const
		{
			if(content_write_refusal(m_session, {}).empty())
			{
				return true;
			}
			return draft_write_refusal(m_session, {}).empty() && !page.published;
		}

		void page_list_screen::move_page(
		  long long id, std::size_t index, const std::vector<long long>& drawn,
		  const std::function<std::string(const page_entry&, std::size_t, std::size_t)>& said,
		  const std::array<std::string, 3>&                                              focus)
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

			enum class outcome
			{
				moved,
				stale,
				live,
				unchanged,
				failed
			};
			std::optional<page_entry> moved;
			std::size_t               position = 0;
			std::size_t               count    = 0;
			// Where the move puts the page in the order as it is now: the
			// outcome, and the order to write when it is a move. Read under
			// the write lock (the scope's BEGIN IMMEDIATE).
			const auto plan = [&](const std::vector<page_entry>& pages) -> std::pair<outcome, std::vector<long long>> {
				std::vector<long long> current;
				for(const auto& page: pages)
				{
					current.push_back(page.id);
				}
				const auto page   = std::ranges::find(pages, id, &page_entry::id);
				const auto placed = page == pages.end() ? std::nullopt : place_page(current, drawn, id, index);
				if(page != pages.end() && placed.has_value())
				{
					moved    = *page;
					count    = placed->size();
					position = static_cast<std::size_t>(std::ranges::find(*placed, id) - placed->begin()) + 1;
				}
				if(page != pages.end() && !may_move(*page))
				{
					return {outcome::live, {}};
				}
				if(!placed.has_value())
				{
					return {outcome::stale, {}};
				}
				if(*placed == current)
				{
					return {outcome::unchanged, {}};
				}
				return {outcome::moved, *placed};
			};

			// History is another connection to the file (revision_db), so it
			// cannot share the order's transaction, and recording it from
			// inside the content scope would wait on the lock this thread
			// holds. So, as a revert does: the move is planned, History is
			// recorded, then the order is planned again and written under one
			// lock. History that cannot be written moves nothing; an order
			// that is then not written (it failed, or the list changed in
			// between) has its "Reordered the pages" row withdrawn, so History
			// never shows a reorder that did not happen.
			auto                     result = outcome::failed;
			std::optional<long long> recorded;
			try
			{
				{
					content_db::transaction_scope scope{m_content};
					result = plan(m_content.load_pages(false)).first;
				}
				if(result == outcome::moved)
				{
					result = outcome::failed;
					if(const auto now = m_content.find_page_by_id(id); now.has_value())
					{
						recorded =
						  m_revisions.record(entity_kind::page, id, to_json(page_snapshot{*now, m_content.load_sections(id)}),
						                     m_session.user_id, std::string{page_reorder_summary});
						content_db::transaction_scope scope{m_content};
						auto [again, order] = plan(m_content.load_pages(false));
						result              = again;
						if(again == outcome::moved)
						{
							result = m_content.reorder_pages(order) ? outcome::moved : outcome::stale;
							if(result == outcome::moved)
							{
								scope.commit();
							}
						}
					}
				}
			}
			catch(const std::exception& e)
			{
				std::cerr << "admin: the pages' new order was not saved: " << e.what() << "\n";
				result = outcome::failed;
			}
			if(recorded.has_value() && result != outcome::moved)
			{
				// Logged by withdraw_reorder when it cannot; the row then holds
				// the page as it still is, with no Revert (history_view.cpp).
				m_revisions.withdraw_reorder(*recorded);
			}

			if(result == outcome::moved && m_on_nav_changed)
			{
				m_on_nav_changed();
			}
			build();
			switch(result)
			{
			case outcome::stale:
				report(stale_list_sentence);
				return;
			case outcome::live:
				report(live_page_move_sentence);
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

		void page_list_screen::drop_page(const std::string& page, int index, const std::string& stamp)
		{
			const auto id    = parse_page_stamp(page);
			const auto drawn = parse_page_stamp(stamp);
			if(!id.has_value() || id->size() != 1 || !drawn.has_value() || index < 0)
			{
				// Not what pages_drag.js sends: redrawn, the outline gone, and
				// the focus on the page's heading rather than wherever Wt puts it.
				if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
				{
					return;
				}
				build();
				ui::focus_heading_in_place("main-content");
				return;
			}
			const auto key = std::to_string(id->front());
			move_page(id->front(), static_cast<std::size_t>(index), *drawn,
			          [](const page_entry& moved, std::size_t position, std::size_t count) {
				          return "Moved " + moved.title + " to position " + std::to_string(position) + " of " +
				                 std::to_string(count) + ".";
			          },
			          {"pages-grip-" + key, "pages-link-" + key, ""});
		}

		void page_list_screen::add_move_buttons(Wt::WContainerWidget* cell, const page_entry& page, std::size_t at)
		{
			const auto  key   = std::to_string(page.id);
			auto* const stack = cell->addNew<Wt::WContainerWidget>();
			stack->setStyleClass("pages-move-stack");
			const auto drawn = m_drawn;
			for(const bool up: {true, false})
			{
				auto* const button =
				  ui::add_icon_button(stack, up ? ui::icon::chevron_up : ui::icon::chevron_down,
				                      "Move " + page.title + (up ? " up" : " down"), up ? "Move up" : "Move down");
				button->setId((up ? "pages-up-" : "pages-down-") + key);
				// add_icon_button's type="button" posts nothing in a page
				// without JavaScript, where these post.
				button->setAttributeValue("type", "submit");
				const bool at_end = up ? at == 0 : at + 1 == drawn.size();
				button->setDisabled(at_end);
				if(at_end)
				{
					continue;
				}
				// One step in the list as drawn: before the page drawn above
				// it, or after the one drawn below.
				const auto to = up ? at - 1 : at + 1;
				button->clicked().connect([this, id = page.id, to, drawn, up, key] {
					const auto same  = std::string{up ? "pages-up-" : "pages-down-"} + key;
					const auto other = std::string{up ? "pages-down-" : "pages-up-"} + key;
					move_page(id, to, drawn,
					          [up](const page_entry& moved, std::size_t, std::size_t) {
						          return "Moved " + moved.title + (up ? " up." : " down.");
					          },
					          // The same button, or at an end the other one.
					          {to == 0 || to + 1 == drawn.size() ? other : same, same, "pages-link-" + key});
				});
			}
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
			payload.snapshot_json = to_draft_json(page_snapshot{created, {}});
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

			ui::add_paragraph(m_body, "Pages on the site appear in the main navigation in this order.",
			                  "pages-order-note")
			  ->setId("pages-order-note");

			const auto pages = m_content.load_pages(false);
			m_drawn.clear();
			for(const auto& page: pages)
			{
				m_drawn.push_back(page.id);
			}

			// The list pages_drag.js drops into, and the order it was drawn
			// in, which a move is checked against.
			auto* const list = m_body->addNew<Wt::WContainerWidget>();
			list->setId("pages-admin-list");
			list->setAttributeValue("data-pages-list", "true");
			list->setAttributeValue("data-pages-build", page_list_stamp(m_drawn));

			Wt::WContainerWidget* header_row = nullptr;
			auto* const           rows       = ui::add_scrolling_table(list, "All pages", &header_row);
			// The grips' column: named, but only for a screen reader.
			ui::add_header_cell(header_row, "Move")->setStyleClass("visually-hidden");
			for(const auto* const label: {"Slug", "Title", "State", "Order"})
			{
				ui::add_header_cell(header_row, label);
			}

			std::set<long long> drafted;
			for(const auto& draft: m_drafts.all())
			{
				if(draft.kind == entity_kind::page)
				{
					drafted.insert(draft.entity_id);
				}
			}

			for(std::size_t at = 0; at < pages.size(); ++at)
			{
				const auto& page    = pages[at];
				const auto  key     = std::to_string(page.id);
				const bool  movable = may_move(page);
				auto* const row     = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");
				row->setId("pages-row-" + key);
				row->setAttributeValue("data-page-id", key);

				// The grip, in a cell of its own: with scripts only,
				// pages_drag.js lifting the row by it (a pointer, or Space or
				// Enter); without scripts the cell is empty and the moves post.
				auto* const grip_cell = ui::add_data_cell(row, "pages-admin-grip");
				if(movable)
				{
					grip_cell->addNew<ui::scripted_slot>(
					  [key, name = page.title](Wt::WContainerWidget* slot) {
						  slot->setStyleClass("pages-grip-slot");
						  auto* const grip = ui::add_icon_button(slot, ui::icon::grip_vertical, "Move " + name);
						  grip->setId("pages-grip-" + key);
						  grip->setAttributeValue("data-pages-grip", "true");
						  grip->setAttributeValue("aria-describedby", "pages-grip-help");
					  },
					  [](Wt::WContainerWidget*) {});
				}

				auto* const slug_cell = row->addNew<Wt::WContainerWidget>();
				slug_cell->setHtmlTagName("td");

				auto* const link = slug_cell->addNew<Wt::WAnchor>(ui::page_link(editor_path(page.slug)));
				// Format before text: a slug is derived from person-typed text.
				set_plain_text(link, page.slug);
				// Every row's link would otherwise be named by its slug alone,
				// which says nothing about what following it does. The visible
				// text stays inside the accessible name, as WCAG 2.5.3 requires.
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + page.slug));
				link->setId("pages-link-" + key);

				add_cell(row, page.title, "page-row-title");

				auto* const state = row->addNew<Wt::WContainerWidget>();
				state->setHtmlTagName("td");
				state->setStyleClass("page-row-state");
				add_state_pill(state, page.published);
				if(drafted.contains(page.id))
				{
					add_pill(state, "Draft", "draft");
				}
				// Where the menu leaves a page on the site out, as nav::build
				// decides (a NEEDS-INPUT title or navigation label): it keeps
				// its place in the order all the same. A page Not on site is
				// never in the menu, and its own pill already says so.
				if(page.published && nav::build({page}).empty())
				{
					add_pill(state, "Not in the menu", "not-in-menu");
				}

				auto* const order = ui::add_data_cell(row, "pages-admin-order");
				if(movable)
				{
					add_move_buttons(order, page, at);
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
			page_editor_screen(const page_entry& page, const render_context& ctx,
			                   std::optional<album_photo_ref> photo        = std::nullopt,
			                   std::optional<std::string>     open_section = std::nullopt);

			// Without JavaScript, a gallery photo's own page in place of the
			// form: false when the page has no such photo (the 404).
			bool photo_found() const { return m_photo_found; }

			// The live page overlaid with the draft's structure and the
			// form's values: what Save draft writes and Publish publishes.
			// Sections in the order the list draws them, numbered 1..n; a
			// section the draft added keeps its negative id.
			page_snapshot form_state() const;

			// The one move, for the move buttons and a drag's drop: section
			// `id` stored at 0-based place `to` in this person's working copy
			// with whatever is typed, the form rebuilt and the move announced.
			// False when nothing moved (refused and said, or already there).
			bool move_section(long long id, std::size_t to);

		protected:
			// A page load's upgrade: the sections become draggable.
			void enableAjax() override;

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
				form_field type;
				form_field heading;
				form_field body;
				form_field asset_key;
				// A gallery's Display select (content/gallery_display.hpp);
				// null for every other type.
				form_field display;
				// An image section's place fields (alt text per use), plain
				// form fields so they work without JavaScript: shown for every
				// image key the viewer may see, filled from this section's own
				// placement for it, and read for the key they were shown for
				// (`place_key`) only.
				place_fields place;
				std::string  place_key;
				// The disclosure's content (ui::add_disclosure), whose parent
				// is the wrapper section-<id>.
				Wt::WContainerWidget* block{nullptr};
			};

			// Reads the live item, its draft and this person's working copy. Never
			// named load(): that is Wt's virtual, which marks the widget loaded.
			void read_saved();
			// The form, built twice when a copy is loaded: first showing what
			// is saved, whose payload is what the copy is measured against
			// (draft_item_editor::build says why), then showing the copy.
			void build();
			// One build of the form from m_base, m_placements and
			// m_album_states.
			void build_form();
			// EVERY rebuild after a press goes through here: read_saved(), build()
			// and working_copy.js's state reset.
			void rebuilt();
			// What the form holds now, as a working copy's payload.
			draft_payload payload_now() const;
			// `states`: the album states to carry, else the form's. Pruned
			// (prune_album_states) to the albums the gallery sections name.
			draft_payload payload_of(const page_snapshot& state, std::vector<placement> placements,
			                         std::optional<std::vector<album_state>> states = std::nullopt) const;
			// Stores the form first, as every press does: false when the press
			// must stop (each reason already said).
			bool stored_first(const std::string& verb);
			// The copy handed to the shared draft (draft_item_editor::
			// submit_typing): false, nothing to hand over; true, handed over
			// and rebuilt; nullopt, refused and reported, the typing kept.
			// `record`: Submit for review's own hand-over, which records a
			// submission (the payload and live as it is now) with the draft.
			std::optional<bool> submit_typing(const std::string& refused, const std::string& failed,
			                                  bool record = false);
			// Whether the copy may be handed over now: not stale, and passing
			// Submit's checks. False: reported, the typing kept.
			bool submittable(const std::string& refused);
			void build_title();
			// The photo page (m_photo) in the form's place: false when the
			// copy has no such gallery section or photo.
			bool build_photo_page();
			// What the shared frame shows: the live row, the draft, and this
			// session's rights as they are now.
			frame_state frame_now() const;
			void        build_page_fields(Wt::WContainerWidget* parent);
			void        build_sections(Wt::WContainerWidget* parent);

			// Preview: stores the form, then opens the preview of this
			// person's copy, or the draft's when there is none.
			void preview_now();
			// Discard my changes: this person's copy only, never the draft.
			void discard_unsaved_now();

			void save_draft();
			// Send back… answered: the draft back to its author, with `note`.
			void send_back_now(const send_back_press& press);
			void add_section();
			void remove_section(long long section_id);
			// A move button's press: the move, then the focus on the pressed
			// button, or its neighbour when that one is now disabled.
			void move_pressed(long long id, std::size_t to, std::string_view which);
			// A drag's drop (section_list_bridge): refused unless the list was
			// drawn by the current build.
			void drop_section(int from, int to, int build);
			// A drop not acted on: the browser's lifted section put back.
			void put_back_drag();
			// The browser's open or close of the section wrapper `wrapper`.
			void section_toggled(const std::string& wrapper, int open);
			// Section `id` drawn open from now on, and opened now: a refusal
			// marking a field in it, or a press inside it.
			void open_section(long long id);
			// data-drag on each section's wrapper: "on" with scripts, two or
			// more sections and the right to move them.
			void mark_draggable(bool scripted);
			// Discards the draft only while it is still `version`.
			void discard_draft(int version);
			void remove_page();

			// Publish…: stores the form and asks, with the summary and the
			// lists describing the draft as the confirm will make it; nothing
			// is handed over yet, so a cancelled question leaves the copy
			// private and the draft as it was.
			void start_publish();
			// The confirm: stores the form again (a plain page posts it with
			// the answer), submits the copy under the draft version the
			// question described (`draft_version`), then publishes.
			void publish_now(std::optional<int> draft_version);
			void unpublish_now();
			// The editor's re-check for a publish-rights press: false (and
			// the reason reported) when it may not go ahead.
			bool may_publish(const std::string& verb);
			void nav_changed();

			// The press's re-check for a draft write: false (and the reason
			// reported) when it may not go ahead.
			bool may_write_draft(const std::string& verb);
			// What page_draft_refusal compares `state` with: the live
			// sections as they are now, and the readable saved draft's.
			page_draft_base draft_base() const;
			// Submit for review's checks (page_draft_refusal), which every
			// hand-over of the copy asks (Submit for review, Publish… at the
			// press and again at its confirm, Unpublish): false, with the
			// fields marked and the reason reported led by `refused` ("The
			// draft was not saved"), when it may not go ahead.
			bool valid_draft(const page_snapshot& state, const std::string& refused = "The draft was not saved");
			// The placements a write of `state` carries (drafts spec §4): the
			// album ones, and each section's only while that section is in
			// `state` showing the key it was written for.
			std::vector<placement> placements_for(const page_snapshot& state) const;
			// Marks the image key fields `refusal` names (every section's
			// error cleared first) and reports the first in the form's order:
			// false when one remains.
			bool show_image_marks(const page_snapshot& state, const draft_refusal& refusal, const std::string& refused);
			// The placement fields under section `id`'s key: shown for `key`
			// with `with`'s words (empty without one), or hidden.
			void show_placement_fields(long long id, const std::string& key, const placement* with);
			void hide_placement_fields(long long id);
			// After the key field changes: the fields follow the key.
			void          key_changed(long long id);
			section_form* section_form_for(long long id);

			// See page_list_screen: references to the stores, never to the
			// render_context, which is a stack temporary.
			content_db&    m_content;
			revision_db&   m_revisions;
			draft_db&      m_drafts;
			auth::user_db& m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. The delete handlers need it because a
			// press by an account that has since been REMOVED must end the
			// session rather than merely refuse — see revocation.hpp.
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_page_id{0};

			// What read_saved() read: the live page, its draft, this person's
			// working copy of it (only when its snapshot reads), what is
			// saved (the draft's snapshot, or the live page) and what the
			// form starts from (the copy's snapshot, or what is saved).
			std::optional<page_entry>   m_live;
			std::optional<draft_entry>  m_draft;
			std::optional<unsaved_copy> m_copy;
			// The copy found, readable or not, and its snapshot when it reads.
			std::optional<unsaved_copy>  m_copy_found;
			std::optional<page_snapshot> m_typed;
			// When the copy this editor saw was stored, readable or not,
			// and whether it could not be read (the note then offers only
			// Discard them).
			std::optional<Wt::WDateTime> m_copy_at;
			bool                         m_copy_unreadable{false};
			page_snapshot                m_saved;
			page_snapshot                m_base;
			bool                         m_draft_unreadable{false};
			// The copy's placements (or the draft's), and any made in the
			// picker since they were loaded: what the next write carries
			// (placements_for).
			std::vector<placement> m_placements;
			// The form's placements when it shows what is saved: the draft's
			// as stored, or, with no draft, the image places' live words.
			std::vector<placement> m_saved_placements;
			// The album changes the form holds: the copy's, else the draft's.
			std::vector<album_state> m_album_states;
			// The tray photos the last valid_draft accepted image keys for
			// (draft_refusal::tray_keys), re-checked by the save after it.
			std::set<std::string> m_checked_tray_keys;

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_title_pills{nullptr};
			working_form*         m_body{nullptr};

			form_field                m_slug;
			form_field                m_title;
			form_field                m_nav_label;
			form_field                m_meta_description;
			std::vector<section_form> m_sections;
			// The sections drawn open, by id: kept across every rebuild
			// (accordion spec §3, open state (d)).
			std::set<long long> m_open_sections;
			// Raised by every drawing of the section list, written on it as
			// data-section-build: a drop from an older list is refused. The
			// same type as the drop's build (section_list_bridge::dropped).
			int m_build_serial{0};
			// Where the browser's drops and toggles arrive; built once, outside
			// what a rebuild clears.
			section_list_bridge* m_bridge = nullptr;

			// A COPY of the context, for media_editor_screen's m_ctx reason:
			// the image picker's handlers fire long after the render that
			// built this screen has returned.
			render_context m_ctx;
			// One picker for every image-key field here, outside m_body,
			// which build() clears, and built here, never in an Ajax update.
			ui::modal_dialog* m_picker{nullptr};
			// The draft banner, the bottom bar, "This page" and the
			// confirmations (draft_editor_frame.hpp), over m_body and the
			// screen's one confirmation popup.
			std::unique_ptr<draft_editor_frame> m_frame;
			// A gallery section's album, edited in the draft
			// (album_draft_editor.hpp).
			std::unique_ptr<album_draft_editor> m_album;
			// Set: this screen is a gallery photo's own page (no JavaScript).
			std::optional<album_photo_ref> m_photo;
			bool                           m_photo_found{true};
		};

		page_editor_screen::page_editor_screen(const page_entry& page, const render_context& ctx,
		                                       std::optional<album_photo_ref> photo,
		                                       std::optional<std::string>     open_section):
		  admin_shell{screen::pages, "Edit page", access_of(ctx.session)},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_drafts{ctx.drafts},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_page_id{page.id},
		  m_ctx{ctx},
		  m_photo{std::move(photo)}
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

			m_body = body()->addNew<working_form>();
			m_body->setStyleClass("page-editor-form");
			m_picker = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			// The section list's drop and toggle, like the picker outside
			// m_body.
			m_bridge = body()->addNew<section_list_bridge>();
			m_bridge->dropped().connect(this, [this](int from, int to, int build) { drop_section(from, to, build); });
			m_bridge->toggled().connect(
			  this, [this](const std::string& wrapper, int open) { section_toggled(wrapper, open); });
			// The confirmation popup, like the picker outside m_body.
			auto* const dialog = body()->addNew<ui::modal_dialog>("editor-dialog", "Confirm");
			m_frame            = std::make_unique<draft_editor_frame>(
        m_body, form_id,
        frame_words{.kind_noun    = "page",
			                         .this_heading = "This page",
			                         .delete_label = "Delete page…",
			                         .publish_id   = "publish-page",
			                         .this_id      = "this-page"},
        *dialog, ctx,
        working_hooks{.owner     = ctx.session.user_id,
			                           .kind      = entity_kind::page,
			                           .id        = page.id,
			                           .may_store = [this](const std::string& verb) { return may_write_draft(verb); },
			                           .payload   = [this] { return payload_now(); },
			                           .rebuilt   = [this] { rebuilt(); },
			                           .report    = [this](const std::string& message) { report(message); },
			                           .alert     = [this](const std::string& message) { status().alert(message); },
			                           .withdraw  = [this](const std::string& message) { status().withdraw(message); }});
			// The page's title: the control that opened a confirmation may be
			// rebuilt away.
			m_frame->set_focus_target(m_title_text);
			// Send back…'s question, like the confirmation popup outside m_body.
			m_frame->set_send_back_popup(*body()->addNew<ui::confirm_popup>("send-back-dialog"));
			// The album popups, built with the screen like the picker.
			m_album = std::make_unique<album_draft_editor>(
			  ctx, *m_picker, add_album_popups(body()),
			  album_draft_host{
			    .said       = [this] { return status().summary()->text().toUTF8(); },
			    .kind_noun  = "page",
			    .may_write  = [this](const std::string& verb) { return may_write_draft(verb); },
			    .exists     = [this] { return m_live.has_value() && m_content.find_page_by_id(m_page_id).has_value(); },
			    .placements = [this]() -> const std::vector<placement>& { return m_placements; },
			    .states     = [this] { return m_album_states; },
			    // A store like any other (working-copy spec): no Submit
			    // checks, which Submit and Publish ask.
			    .write =
			      [this](std::vector<album_state> states) {
				      const auto state   = form_state();
				      const auto payload = payload_of(state, placements_for(state), std::move(states));
				      const auto outcome = m_frame->store_now(payload);
				      if(!outcome.has_value())
				      {
					      return album_write{.refusal = status().summary()->text().toUTF8()};
				      }
				      if(*outcome == store_outcome::failed)
				      {
					      return album_write{.saved = draft_save::failed, .refusal = std::string{working_failed_words}};
				      }
				      if(*outcome == store_outcome::other_tab)
				      {
					      return album_write{.saved = draft_save::stale, .refusal = std::string{other_tab_words}};
				      }
				      return album_write{.saved = draft_save::saved};
			      },
			    .rebuilt      = [this] { rebuilt(); },
			    .report_stale = [this] { report(std::string{other_tab_words}); },
			    .report       = [this](const std::string& message) { report(message); },
			    .announce = [this](const std::string& message, const std::string& note) { announce(message, note); }});
			// /open/<section>: that section drawn open, with or without
			// JavaScript (an id the page does not have opens nothing).
			if(open_section.has_value())
			{
				m_open_sections.insert(section_id_of(*open_section));
			}
			read_saved();
			build();
		}

		void page_editor_screen::rebuilt()
		{
			read_saved();
			build();
			// What the form shows is what is stored: nothing typed is waiting.
			m_frame->mark_clean();
		}

		draft_payload page_editor_screen::payload_of(const page_snapshot& state, std::vector<placement> placements,
		                                             std::optional<std::vector<album_state>> states) const
		{
			draft_payload payload;
			payload.snapshot_json = to_draft_json(state);
			payload.placements    = std::move(placements);
			payload.album_states  = states.has_value() ? std::move(*states) : m_album_states;
			// A state follows the albums the page's gallery sections name, and
			// one equal to the live album now is no change.
			if(!payload.album_states.empty())
			{
				std::set<std::string> shown;
				for(const auto& section: state.sections)
				{
					if(section.type == "gallery" && !section.asset_key.empty())
					{
						shown.insert(section.asset_key);
					}
				}
				const auto loaded = m_ctx.manifest.load();
				// Unread, every album would read as empty, and a state only
				// reordering its photos would merge to that and be dropped.
				const auto live = [&loaded](const std::string& album) {
					return album_photos_of(loaded.document.media_items, album);
				};
				prune_album_states(payload.album_states, shown, loaded.parse_failed ? live_album_reader{} : live);
			}
			return payload;
		}

		draft_payload page_editor_screen::payload_now() const
		{
			const auto state = form_state();
			return payload_of(state, placements_for(state));
		}

		bool page_editor_screen::stored_first(const std::string& verb)
		{
			// The press has re-checked already; the store's own re-check
			// says the same verb if it refuses after all.
			const auto outcome = m_frame->store_now(std::nullopt, false, verb);
			return outcome.has_value() && *outcome != store_outcome::failed && *outcome != store_outcome::other_tab;
		}

		std::optional<bool> page_editor_screen::submit_typing(const std::string& refused, const std::string& failed,
		                                                      bool record)
		{
			if(!m_frame->has_copy())
			{
				return false;
			}
			if(!submittable(refused))
			{
				return std::nullopt;
			}
			const auto payload  = payload_now();
			const auto based_on = m_draft.has_value()
			                        ? m_draft->based_on_revision
			                        : m_revisions.latest_revision_id(entity_kind::page, m_page_id).value_or(0);
			// Version-checked against the draft this editor loaded: two
			// Submit presses racing, the second refused rather than
			// overwriting.
			// The tray photos the checks accepted are looked for again under
			// the save's lock: a coach's Delete since is refused on the
			// section's image key.
			// Submit for review keeps what was submitted and what it was
			// compared with, in the save's own transaction.
			const auto submission = record ? submission_for(m_ctx, entity_kind::page, m_page_id, payload) : std::nullopt;
			switch(m_drafts.save(entity_kind::page, m_page_id, payload,
			                     m_draft.has_value() ? std::optional<int>{m_draft->version} : std::nullopt,
			                     m_session.user_id, based_on, m_checked_tray_keys, submission))
			{
			case draft_save::stale:
				report(stale_copy_sentence("page"));
				return std::nullopt;
			case draft_save::photo_gone:
			{
				const auto    state = form_state();
				const auto    gone  = tray_keys_gone(m_ctx, m_checked_tray_keys);
				draft_refusal refusal;
				for(const auto& section: state.sections)
				{
					if(gone.contains(section.asset_key) && content::section_asset_key_is_image(section.type))
					{
						refusal.marks.push_back(draft_field_mark{.field        = draft_field::image,
						                                         .section_id   = section.id,
						                                         .message      = std::string{photo_left_tray},
						                                         .sentence     = std::string{photo_left_tray},
						                                         .stands_alone = true});
					}
				}
				// The sections showing a photo that left the tray, marked; when
				// none can be found (the form changed under the press), the
				// sentence alone.
				if(refusal.marks.empty())
				{
					report(draft_refusal{.sentence = std::string{photo_left_tray}, .stands_alone = true}.led(refused));
				}
				else
				{
					show_image_marks(state, refusal, refused);
				}
				return std::nullopt;
			}
			case draft_save::failed:
				report(failed);
				return std::nullopt;
			case draft_save::saved:
				break;
			}
			// The typing is in the draft now: the copy has done its job.
			m_frame->end_copy();
			rebuilt();
			return true;
		}

		bool page_editor_screen::submittable(const std::string& refused)
		{
			if(const auto stale = m_frame->stale_sentence(); stale.has_value())
			{
				report(*stale);
				return false;
			}
			return valid_draft(form_state(), refused);
		}

		void page_editor_screen::read_saved()
		{
			m_live  = m_content.find_page_by_id(m_page_id);
			m_draft = m_drafts.find(entity_kind::page, m_page_id);
			m_copy  = std::nullopt;
			m_copy_found.reset();
			m_typed.reset();
			m_copy_at.reset();
			m_copy_unreadable  = false;
			m_draft_unreadable = false;
			m_album_states     = m_draft.has_value() ? m_draft->payload.album_states : std::vector<album_state>{};
			if(!m_live.has_value())
			{
				return;
			}

			std::optional<page_snapshot> parsed;
			if(m_draft.has_value())
			{
				parsed             = page_from_json(m_draft->payload.snapshot_json);
				m_draft_unreadable = !parsed.has_value();
			}
			// The live row's identity and state, whatever the draft (or the
			// copy) says: neither is theirs to change.
			const auto owned = [this](page_snapshot& snapshot) {
				snapshot.page.id        = m_live->id;
				snapshot.page.published = m_live->published;
				// Set on the Pages list alone: an old draft's order is ignored.
				snapshot.page.nav_order = m_live->nav_order;
				for(auto& section: snapshot.sections)
				{
					section.page_id = m_page_id;
				}
			};
			m_saved = parsed.value_or(page_snapshot{*m_live, m_content.load_sections(m_page_id)});
			owned(m_saved);
			m_base = m_saved;
			// Each image place starts from its own live words when the draft
			// holds none for its image (alt text per use), and its fields
			// show them, so an untouched form, a draft saved before every
			// place carried words included, is no change: Publish keeps a
			// place's live words when the draft has none.
			m_saved_placements =
			  with_live_words(m_ctx, m_draft.has_value() ? m_draft->payload.placements : std::vector<placement>{},
			                  page_image_places(m_saved));
			m_placements = m_saved_placements;

			// This person's working copy: the form starts from it. One that
			// does not read is passed over (the note says so, and the next
			// store replaces it).
			m_copy_found = m_drafts.find_unsaved(m_session.user_id, entity_kind::page, m_page_id);
			if(!m_copy_found.has_value())
			{
				return;
			}
			m_copy_at  = m_copy_found->saved_at;
			auto typed = page_from_json(m_copy_found->payload.snapshot_json);
			if(!typed.has_value())
			{
				m_copy_unreadable = true;
				return;
			}
			owned(*typed);
			m_typed = std::move(typed);
			m_copy  = m_copy_found;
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

			// From the form's sections, each over the base section with its
			// id: a field this type does not edit keeps whatever it held. The
			// control is absent, so there is no value to read, and blanking it
			// would throw away a heading the moment someone flipped a section
			// to a type without one and back again.
			std::vector<section_entry> sections;
			for(const auto& fields: m_sections)
			{
				const auto    found = std::ranges::find(m_base.sections, fields.id, &section_entry::id);
				section_entry entry = found != m_base.sections.end() ? *found : section_entry{};
				entry.id            = fields.id;
				// The editor knows which page it is editing. Never the form.
				entry.page_id = m_page_id;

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
				if(fields.display.control != nullptr)
				{
					const auto shown = dynamic_cast<const Wt::WComboBox*>(fields.display.control)->currentIndex();
					if(shown >= 0 && static_cast<std::size_t>(shown) < content::gallery_displays.size())
					{
						entry.gallery_display =
						  std::string{content::gallery_displays.at(static_cast<std::size_t>(shown)).spelling};
					}
				}
				sections.push_back(std::move(entry));
			}
			// The order is the list's: the ordinals are its places, 1..n.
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
			if(!m_live.has_value())
			{
				build_form();
				return;
			}
			// What is saved first: its payload is the copy's base.
			m_base         = m_saved;
			m_placements   = m_saved_placements;
			m_album_states = m_draft.has_value() ? m_draft->payload.album_states : std::vector<album_state>{};
			build_form();
			auto base = payload_now();
			if(m_copy.has_value() && m_typed.has_value())
			{
				m_base         = *m_typed;
				m_placements   = with_live_words(m_ctx, m_copy->payload.placements, page_image_places(m_base));
				m_album_states = m_copy->payload.album_states;
				build_form();
			}
			m_frame->loaded(std::move(base), m_copy_found);
		}

		void page_editor_screen::build_form()
		{
			m_body->clear();
			m_sections.clear();
			m_slug             = {};
			m_title            = {};
			m_nav_label        = {};
			m_meta_description = {};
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
			if(m_photo.has_value())
			{
				m_photo_found = build_photo_page();
				return;
			}
			const auto state = frame_now();
			m_frame->add_banner(m_body, state);
			m_frame->add_unsaved_note(m_body, state);
			// Without JavaScript a confirmation is part of the page, here at
			// the top, where a page load puts the reader.
			m_frame->add_confirm_host(m_body);
			build_page_fields(m_body);
			build_sections(m_body);
			m_frame->add_bar(
			  m_body, state, [this] { save_draft(); }, [this] { start_publish(); },
			  [this](int version) { discard_draft(version); }, [this] { preview_now(); },
			  [this] { discard_unsaved_now(); }, [this](const send_back_press& press) { send_back_now(press); });
			m_frame->add_this_block(
			  m_body, state, [this] { unpublish_now(); }, [this] { remove_page(); },
			  "Take " + m_live->title + " off the site? It stays here and can be published again.",
			  "Delete the page '" + m_live->slug + "'? It leaves the site at once, with its sections and its draft.");
		}

		bool page_editor_screen::build_photo_page()
		{
			// The section as its placement key spells it: "12", or "new-1"
			// for the one a draft added with id -1.
			const auto& section = m_photo->section;
			const auto  id      = section_id_of(section);
			const auto  found   = std::ranges::find(m_base.sections, id, &section_entry::id);
			if(id == 0 || found == m_base.sections.end() || found->type != "gallery" || found->asset_key.empty())
			{
				return false;
			}
			const auto album = found->asset_key;
			const auto slug  = m_live->slug;
			return m_album->build_photo_page(
			  m_body, photo_page{.block = album_block{
			                       .prefix = section_prefix(id),
			                       .names  = [album] { return album_names{.live = album, .draft = album}; },
			                       .photo_path =
			                         [slug, section](std::size_t n) { return page_album_photo_path(slug, section, n); }},
			                     .n = m_photo->n,
			                     // The editor with this gallery's section drawn
			                     // open, scrolled to its album.
			                     .back_path   = page_open_section_path(slug, section),
			                     .back_anchor = section_prefix(id) + "-album",
			                     .go          = [this](const std::string& path, const std::string& fragment) {
                             m_frame->leave_for(path, fragment);
			                     }});
		}

		frame_state page_editor_screen::frame_now() const
		{
			const auto review = review_state_of(m_ctx, entity_kind::page, m_page_id, m_draft.has_value());
			return frame_state{.live             = m_live->published,
			                   .draft            = m_draft,
			                   .draft_unreadable = m_draft_unreadable,
			                   // A History revert (or any other recorded change to the live
			                   // page) since the draft was started.
			                   .draft_older = m_draft.has_value() &&
			                                  m_revisions.latest_revision_id(entity_kind::page, m_page_id).value_or(0) !=
			                                    m_draft->based_on_revision,
			                   .publisher    = publish_refusal(m_session, {}).empty(),
			                   .may_delete   = true,
			                   .preview_path = preview_path(m_live->slug),
			                   .changes_path = changes_path(entity_kind::page, m_live->slug, {.of = changes_of::draft}),
			                   .unsaved_from = m_copy_at,
			                   .unsaved_unreadable    = m_copy_unreadable,
			                   .unsaved_photo_removed = m_copy.has_value() && m_copy->photo_removed,
			                   .has_copy              = m_copy_found.has_value(),
			                   .send_back_to          = review.send_back_to,
			                   .cannot_send_back_to   = review.cannot_send_back_to,
			                   .sent_back_by          = review.sent_back_by,
			                   .review_task_id        = review.task_id};
		}

		void page_editor_screen::build_title()
		{
			set_plain_text(m_title_text, m_typed.has_value() ? m_typed->page.title : m_saved.page.title);
			add_state_pill(m_title_pills, m_live->published, "page-state-text");
			if(m_draft.has_value())
			{
				add_pill(m_title_pills, "Draft", "draft");
			}
		}

		void page_editor_screen::build_page_fields(Wt::WContainerWidget* parent)
		{
			const auto& page = m_base.page;

			auto* const group = parent->addNew<Wt::WContainerWidget>();
			group->setStyleClass("editor-group editor-group-details");
			group->setId(std::string{page_details_anchor});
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
			m_meta_description = add_form_field(form, "page-meta-description", "Meta description",
			                                    std::make_unique<Wt::WTextArea>(), false);
			ui::add_field_help(m_slug, "Slug",
			                   "The last part of this page's address: " + site_address(m_ctx.site_url) +
			                     "/<slug>. Lower-case letters, digits and hyphens. Changing it changes the address, "
			                     "and old links to the page stop working.");
			ui::add_field_help(m_title, "Title",
			                   "The page's main heading, and the name shown in the browser tab and in search results.");
			ui::add_field_help(m_nav_label, "Navigation label",
			                   "The page's name in the site's menu. Leave it blank to use the title.");
			ui::add_field_help(m_meta_description, "Meta description",
			                   "One or two sentences that search engines may show under the page's name in their "
			                   "results. Visitors don't see it on the page.");
			// No Published checkbox (drafts spec §7): publishing is the bar's
			// Publish…, and taking a page off the site is Unpublish… below.

			m_slug.control->setValueText(Wt::WString::fromUTF8(page.slug));
			m_title.control->setValueText(Wt::WString::fromUTF8(page.title));
			m_nav_label.control->setValueText(Wt::WString::fromUTF8(page.nav_label));
			m_meta_description.control->setValueText(Wt::WString::fromUTF8(page.meta_description));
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

			// The list the sections are drawn in, in order: what a drag lifts
			// from (section_drag.js) and the build a drop names.
			++m_build_serial;
			auto* const list = group->addNew<Wt::WContainerWidget>();
			list->setId("section-list");
			list->setStyleClass("section-list");
			list->setAttributeValue("data-section-list", "");
			list->setAttributeValue("data-section-build", std::to_string(m_build_serial));

			// In the order the list shows, which is the ordinals' (they were
			// written 1..n from it).
			auto ordered = m_base.sections;
			std::ranges::stable_sort(ordered, {}, &section_entry::ordinal);
			const auto count = ordered.size();
			for(std::size_t position = 0; position < count; ++position)
			{
				const auto&       section = ordered[position];
				const auto* const info    = content::find_section_type(section.type);
				const auto        known   = type_index(section.type);

				// Keyed on the row id (or, for a section the draft added, its
				// draft-only id), never on its place in the list, which every
				// move changes: an id that moved from one section to another
				// would leave an e2e selector, or a <label for>, quietly
				// addressing a different section than the one it was written
				// against.
				const auto prefix = section_prefix(section.id);

				// A disclosure (accordion spec §3): closed unless it is in the
				// open set. The group is new in every rebuild, so the <details>
				// is written as part of its innerHTML, never created alone.
				auto* const block = ui::add_disclosure(list, prefix, "section-block", section_summary(section),
				                                       m_open_sections.contains(section.id),
				                                       section_summary_suffix(section, position + 1, count));
				block->setStyleClass("admin-form section-block-body");
				auto* const wrapper = block->parent();
				wrapper->setAttributeValue("data-section-index", std::to_string(position));
				// What the summary says once the heading is erased: section_drag.js
				// keeps the summary in step with the Heading field as it is typed.
				wrapper->setAttributeValue("data-section-untitled", section_untitled(section.type));
				// Drawn open or not: section_drag.js reports a toggle only when it
				// differs, so a section arriving open is not reported back.
				wrapper->setAttributeValue("data-section-open", m_open_sections.contains(section.id) ? "1" : "0");
				if(info == nullptr)
				{
					// What the Type select's first option ("Keep unrecognized
					// type (…)") is called in the bar, when chosen again.
					wrapper->setAttributeValue("data-section-unrecognized", section_type_label(section.type));
				}

				section_form fields;
				fields.id    = section.id;
				fields.block = block;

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
					set_plain_text(notice, "This section's type, '" + section.type +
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
				ui::add_field_help(fields.type, "Type",
				                   "What kind of section this is. The type decides which fields it has and how it "
				                   "looks on the page.");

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
					ui::add_field_help(fields.heading, "Heading",
					                   "The section's heading on the page. Leave it blank for a section that needs "
					                   "none. It also names the section in this list.");
				}

				if(info != nullptr && content::uses_field(type_info, content::section_field::body))
				{
					fields.body = add_form_field(block, prefix + "-body", "Body", std::make_unique<Wt::WTextArea>(), false);
					fields.body.control->setValueText(Wt::WString::fromUTF8(section.body));
					// Before the wrap, which moves the field out of its group.
					ui::add_field_help(fields.body, "Body",
					                   "The section's text. Use the toolbar for bold, links, lists and headings.");
					auto* const area = dynamic_cast<Wt::WTextArea*>(fields.body.control);
					ui::add_md_editor(area, prefix + "-body", m_ctx.site_url);
				}

				if(info != nullptr && content::uses_field(type_info, content::section_field::asset_key))
				{
					// The label comes from the registry, not from the column
					// name. `gallery` overloads asset_key to name an ALBUM.
					const auto asset_id = prefix + "-asset-key";
					fields.asset_key    = add_form_field(block, asset_id, std::string{type_info.asset_key_label},
					                                     std::make_unique<Wt::WLineEdit>(), false);
					fields.asset_key.control->setValueText(Wt::WString::fromUTF8(section.asset_key));

					auto* const help = add_paragraph(block, std::string{type_info.asset_key_help}, "field-help");
					help->setId(asset_id + "-help");
					// add_form_field already pointed aria-describedby at the
					// error element; both ids have to be listed or naming the
					// help text silently unnames the error.
					fields.asset_key.control->setAttributeValue("aria-describedby",
					                                            asset_id + "-help " + asset_id + "-error");
					ui::add_field_help(fields.asset_key, std::string{type_info.asset_key_label},
					                   std::string{type_info.asset_key_help});
					// Its help is the paragraph above, word for word: the field
					// stays described by the paragraph alone, not twice.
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
						  "Image for section " + std::to_string(position + 1) + " of " + m_title_text->text().toUTF8(),
						  [this](const std::string& message, const std::string& note) { announce(message, note); },
						  placement_hook{.where   = where,
						                 .current = [this, where]() -> std::optional<placement> {
							                 const auto found = std::ranges::find(m_placements, where, &placement::where);
							                 return found != m_placements.end() ? std::optional{*found} : std::nullopt;
						                 },
						                 .placed =
						                   [this, id = section.id](const placement& made, const picker_review&) {
							                   std::erase_if(m_placements,
							                                 [&made](const placement& p) { return p.where == made.where; });
							                   m_placements.push_back(made);
							                   show_placement_fields(id, made.key, &made);
							                   return true;
						                   }},
						  // A pick is a change the server marks: it stays one
						  // whatever the field then holds, until a save.
						  [this] { m_frame->mark_dirty(); });

						// The place's words as plain fields under the key, so
						// any image can be described without JavaScript too;
						// the picker's step fills them. This section's own
						// placement for its image (read_saved() started it from the
						// place's live words), never another place's.
						fields.place = add_place_fields(block, prefix);
						fields.place.box->hide();
						const auto placed = std::ranges::find_if(
						  m_placements, [&](const placement& p) { return p.where == where && p.key == section.asset_key; });
						if(!section.asset_key.empty() && (!visible || visible->contains(section.asset_key)))
						{
							fields.place_key = section.asset_key;
							fields.place.set(placed != m_placements.end() ? placed->words() : media::place_words{});
							fields.place.box->show();
						}
						fields.asset_key.control->changed().connect(this, [this, id = section.id] { key_changed(id); });
						// A key typed and left is judged by the fields, so one
						// typed back is no change (a pick is marked above).
						fields.asset_key.control->changed().connect(this, [this] { m_frame->recheck_dirty(); });
					}

					// From the SAVED type, like every field here: a section
					// switched to gallery in the dropdown gets these once the
					// draft is saved and rebuilt, not before.
					if(info != nullptr && info->id == "gallery")
					{
						// How the photos are laid out. A select, so it is
						// stored the moment it changes (working_copy.js).
						auto display = std::make_unique<Wt::WComboBox>();
						for(const auto& option: content::gallery_displays)
						{
							display->addItem(std::string{option.label});
						}
						display->setCurrentIndex(static_cast<int>(content::gallery_display_of(section.gallery_display)));
						const auto display_id = prefix + "-display";
						fields.display        = add_form_field(block, display_id, "Display", std::move(display), false);
						ui::add_field_help(fields.display, "Display",
						                   "How the gallery's photos are laid out: Automatic picks by how many there "
						                   "are, Grid shows them all, Strip shows one row to scroll through.");

						auto* const field = fields.asset_key.control;
						// A refusal for a missing name stays on the Album field
						// until something is typed there.
						field->changed().connect([album = fields.asset_key] { clear_field_error(album); });
						// Without JavaScript a tile links to the photo's own
						// page, by the section's placement spelling.
						const auto segment = prefix.substr(std::string_view{"section-"}.size());
						m_album->build(
						  block,
						  album_block{.prefix = prefix,
						              .names =
						                [field] {
							                const auto name = trim(field->valueText().toUTF8());
							                return album_names{.live = name, .draft = name};
						                },
						              .follow        = field,
						              .add_label     = "Add image to this album: section " + std::to_string(position + 1),
						              .heading_level = 4,
						              .name_missing =
						                [this, id = section.id, album = fields.asset_key](const std::string& message) {
							                open_section(id);
							                set_field_error(album, message);
							                album.control->setFocus();
						                },
						              .photo_path = [slug = m_live->slug, segment](
						                              std::size_t n) { return page_album_photo_path(slug, segment, n); }});
					}
				}

				if(drafting)
				{
					const auto  number = std::to_string(position + 1);
					auto* const row    = block->addNew<Wt::WContainerWidget>();
					row->setStyleClass("admin-actions section-moves");
					// One group per section (its moves and Delete), so its
					// buttons are told apart from every other section's.
					row->setAttributeValue("role", "group");
					row->setAttributeValue("aria-label", "Section " + number + " actions");
					const auto last = count - 1;
					struct move_button
					{
						std::string_view which;
						std::string_view label;
						std::size_t      to;
						bool             enabled;
					};
					const std::array<move_button, 4> moves{{
					  {"first", "First", 0, position > 0},
					  {"earlier", "Move earlier", position > 0 ? position - 1 : 0, position > 0},
					  {"later", "Move later", position < last ? position + 1 : last, position < last},
					  {"last", "Last", last, position < last},
					}};
					for(const auto& move: moves)
					{
						auto* const button = ui::add_button(row, std::string{move.label}, ui::button_kind::secondary,
						                                    prefix + "-" + std::string{move.which}, ui::button_size::small);
						button->setDisabled(!move.enabled);
						button->clicked().connect(
						  [this, id = section.id, to = move.to, which = move.which] { move_pressed(id, to, which); });
					}

					auto* const remove =
					  ui::add_button(row, "Delete section…", ui::button_kind::destructive, prefix + "-delete");
					// Every section's button would otherwise share one
					// accessible name.
					remove->setAttributeValue("aria-label", "Delete section " + number + "…");
					const auto target  = section.id;
					const auto ordinal = static_cast<int>(position + 1);
					remove->clicked().connect([this, target, ordinal, prefix] {
						m_frame->ask({.title    = "Delete section " + std::to_string(ordinal),
						              .question = "Delete section " + std::to_string(ordinal) +
						                          " from this draft? The live page keeps it until the draft is published.",
						              .confirm_label = "Delete section",
						              .confirm_id    = prefix + "-delete-confirm",
						              .action        = [this, target] { remove_section(target); }});
					});
				}

				// A press inside a section keeps it open (accordion spec §3):
				// without JavaScript the page comes back from every press
				// drawn by the server, and with it the next rebuild draws the
				// open set. (A control built later, on the Ajax upgrade, is
				// not hooked; the browser's own toggle report covers it.)
				open_on_press(block, [this, id = section.id] { open_section(id); });

				m_sections.push_back(fields);
			}
			mark_draggable(Wt::WApplication::instance()->environment().ajax());

			auto* const add_block = group->addNew<Wt::WContainerWidget>();
			add_block->setStyleClass("admin-actions");
			auto* const add = ui::add_button(add_block, "Add section", ui::button_kind::secondary, "add-section");
			add->clicked().connect([this] { add_section(); });
		}

		// ── Writing the draft ─────────────────────────────────────────────────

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
				rebuilt();
				report(refusal);
				return false;
			}
			if(!m_live.has_value() || !m_content.find_page_by_id(m_page_id).has_value())
			{
				report("This page no longer exists, so nothing was saved.");
				rebuilt();
				return false;
			}
			return true;
		}

		page_draft_base page_editor_screen::draft_base() const
		{
			page_draft_base base{.page_id = m_page_id, .live_sections = m_content.load_sections(m_page_id)};
			if(m_draft.has_value() && !m_draft_unreadable)
			{
				base.draft_sections = m_saved.sections;
			}
			return base;
		}

		bool page_editor_screen::valid_draft(const page_snapshot& state, const std::string& refused)
		{
			const auto refusal  = page_draft_refusal(m_ctx, state, placements_for(state), draft_base());
			m_checked_tray_keys = refusal.tray_keys;
			clear_field_error(m_slug);
			clear_field_error(m_title);
			// The page's own fields first: the image keys are asked only once
			// they pass, and keep their marks until then.
			if(refusal && !refusal.marks.empty() && refusal.marks.front().field != draft_field::image)
			{
				const auto& mark = refusal.marks.front();
				set_field_error(mark.field == draft_field::title ? m_title : m_slug, mark.message);
				report(refusal.led(refused));
				return false;
			}
			if(!show_image_marks(state, refusal, refused))
			{
				return false;
			}
			// Then every album photo the copy added or re-described: the
			// sentence names the photo, so no field is marked.
			if(const auto albums = album_states_refusal(m_ctx, payload_of(state, {}).album_states); albums)
			{
				report(albums.led(refused));
				return false;
			}
			return true;
		}

		bool page_editor_screen::show_image_marks(const page_snapshot& state, const draft_refusal& refusal,
		                                          const std::string& refused)
		{
			std::optional<draft_refusal> first_problem;
			for(auto& fields: m_sections)
			{
				if(fields.asset_key.control == nullptr)
				{
					continue;
				}
				clear_field_error(fields.asset_key);
				if(fields.place.box != nullptr)
				{
					clear_field_error(fields.place.alt);
				}
				// A section whose form has no key field (its type changed in
				// the picker since the form was built) is not asked about here.
				for(const auto& mark: refusal.marks)
				{
					if(mark.field != draft_field::image || mark.section_id != fields.id)
					{
						continue;
					}
					// A closed section's field cannot take the focus.
					open_section(fields.id);
					const auto section = std::ranges::find(state.sections, fields.id, &section_entry::id);
					if(mark.needs_alt_text && section != state.sections.end() && fields.place.box != nullptr)
					{
						// The fields to describe it in, shown now if they were
						// not (a key typed without JavaScript), and the words on
						// its Alt text.
						if(fields.place.box->isHidden() || fields.place_key != section->asset_key)
						{
							show_placement_fields(fields.id, section->asset_key, nullptr);
						}
						set_field_error(fields.place.alt, mark.message);
					}
					else
					{
						set_field_error(fields.asset_key, mark.message);
					}
					if(!first_problem.has_value())
					{
						first_problem = draft_refusal{.sentence = mark.sentence, .stands_alone = mark.stands_alone};
					}
				}
			}
			if(first_problem.has_value())
			{
				report(first_problem->led(refused));
				return false;
			}
			return true;
		}

		std::vector<placement> page_editor_screen::placements_for(const page_snapshot& state) const
		{
			// The placement fields, when shown for the key the section has.
			const auto typed = [this](const section_entry& section) -> const section_form* {
				const auto form = std::ranges::find(m_sections, section.id, &section_form::id);
				if(form == m_sections.end() || form->place.box == nullptr || form->place.box->isHidden() ||
				   section.asset_key.empty() || form->place_key != section.asset_key)
				{
					return nullptr;
				}
				return &*form;
			};
			const auto from_fields = [](placement& p, const section_form& form) {
				const auto words = form.place.get();
				p.alt_text       = words.alt_text;
				p.credit         = words.credit;
				p.decorative     = words.decorative;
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
				const auto section = std::ranges::find_if(
				  state.sections, [&p](const section_entry& s) { return placement_where(s.id) == p.where; });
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
			// Words typed for a key with no placement yet (a key named
			// without the picker, or a place with no words before).
			for(const auto& section: state.sections)
			{
				const auto* const form = typed(section);
				if(form == nullptr || form->place.blank())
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
			if(form == nullptr || form->place.box == nullptr)
			{
				return;
			}
			form->place_key = key;
			form->place.set(with != nullptr ? with->words() : media::place_words{});
			form->place.box->show();
		}

		void page_editor_screen::hide_placement_fields(long long id)
		{
			auto* const form = section_form_for(id);
			if(form == nullptr || form->place.box == nullptr)
			{
				return;
			}
			form->place_key.clear();
			form->place.box->hide();
		}

		void page_editor_screen::key_changed(long long id)
		{
			auto* const form = section_form_for(id);
			if(form == nullptr || form->place.box == nullptr)
			{
				return;
			}
			const auto key = trim(form->asset_key.control->valueText().toUTF8());
			if(!key.empty() && key == form->place_key && !form->place.box->isHidden())
			{
				return;
			}
			if(key.empty() || !(may_edit_content(m_session) || drafter_visible_keys(m_ctx).contains(key)))
			{
				hide_placement_fields(id);
				return;
			}
			// This section's own words for the image named now, or none:
			// never the words another image had here.
			const auto where = placement_where(id);
			const auto placed =
			  std::ranges::find_if(m_placements, [&](const placement& p) { return p.where == where && p.key == key; });
			show_placement_fields(id, key, placed != m_placements.end() ? &*placed : nullptr);
		}

		void page_editor_screen::save_draft()
		{
			if(!may_write_draft("submitted") || !stored_first("submitted"))
			{
				return;
			}
			const auto submitted = submit_typing("The draft was not saved",
			                                     "Your changes could not be submitted. Try again in a moment.", true);
			if(!submitted.has_value())
			{
				return;
			}
			if(!*submitted)
			{
				report("There are no changes to submit.");
				return;
			}
			// The review task follows the draft; a failure there is said and
			// the submit stands.
			const auto note = admin::after_submit(m_ctx, entity_kind::page, m_page_id, m_session.user_id);
			announce("Submitted for review.", note.value_or(std::string{}));
		}

		void page_editor_screen::send_back_now(const send_back_press& press)
		{
			if(!may_publish("sent back") || !stored_first("sent back"))
			{
				return;
			}
			const auto refusal = admin::send_back(m_ctx, entity_kind::page, m_page_id, press.note, press.draft_version);
			if(refusal.has_value())
			{
				// Empty: the sign-in ended, and the tab is already retired.
				if(!refusal->empty())
				{
					rebuilt();
					report(*refusal);
				}
				return;
			}
			rebuilt();
			announce("Sent back to " + press.author + ".");
		}

		void page_editor_screen::preview_now()
		{
			if(!may_write_draft("previewed") || !stored_first("previewed"))
			{
				return;
			}
			// The preview shows this person's copy, else the draft, else live.
			m_frame->leave_for(preview_path(m_live->slug));
		}

		void page_editor_screen::discard_unsaved_now()
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = m_frame->discard_refusal(); refusal.has_value())
			{
				report(*refusal);
				return;
			}
			if(!m_frame->end_copy() &&
			   m_drafts.find_unsaved(m_session.user_id, entity_kind::page, m_page_id).has_value())
			{
				report("Your changes could not be discarded. Try again in a moment.");
				return;
			}
			rebuilt();
			announce(m_draft.has_value() ? "Discarded your changes. This is the draft."
			                             : "Discarded your changes. This is the live page.");
		}

		void page_editor_screen::add_section()
		{
			if(!may_write_draft("added"))
			{
				return;
			}
			// What is typed and the new section are stored together, then
			// the form is rebuilt from the copy: nothing typed is lost.
			auto      state  = form_state();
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

			const auto outcome = m_frame->store_now(payload_of(state, placements_for(state)), false, "added");
			if(!outcome.has_value() || *outcome == store_outcome::failed || *outcome == store_outcome::other_tab)
			{
				return;
			}
			// A new section is drawn open: its type is the first thing asked.
			m_open_sections.insert(created.id);
			rebuilt();
			announce("Added a section. Choose its type.");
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
				report("That section is no longer here.");
				return;
			}
			const auto ordinal = found->ordinal;
			state.sections.erase(found);
			int renumbered = 0;
			for(auto& section: state.sections)
			{
				section.ordinal = ++renumbered;
			}
			// An image placed in that section goes with it: the section is no
			// longer in `state`, so placements_for drops it.
			const auto outcome = m_frame->store_now(payload_of(state, placements_for(state)), false, "deleted");
			if(!outcome.has_value() || *outcome == store_outcome::failed || *outcome == store_outcome::other_tab)
			{
				return;
			}
			rebuilt();
			announce("Deleted section " + std::to_string(ordinal) + ".");
		}

		bool page_editor_screen::move_section(long long id, std::size_t to)
		{
			if(!may_write_draft("moved"))
			{
				return false;
			}
			auto       state = form_state();
			const auto found = std::ranges::find(state.sections, id, &section_entry::id);
			if(found == state.sections.end())
			{
				report("That section is no longer here.");
				return false;
			}
			const auto count = state.sections.size();
			const auto from  = static_cast<std::size_t>(found - state.sections.begin());
			to               = std::min(to, count - 1);
			if(from == to)
			{
				return false;
			}
			auto moved = std::move(*found);
			state.sections.erase(found);
			state.sections.insert(state.sections.begin() + static_cast<std::ptrdiff_t>(to), moved);
			int ordinal = 0;
			for(auto& section: state.sections)
			{
				section.ordinal = ++ordinal;
			}
			// A store of the working copy with whatever is typed, as Add
			// section is (accordion spec §3: every move is a store).
			const auto outcome = m_frame->store_now(payload_of(state, placements_for(state)), false, "moved");
			if(!outcome.has_value() || *outcome == store_outcome::failed || *outcome == store_outcome::other_tab)
			{
				return false;
			}
			// Open or closed as it was: a move button's press, from inside the
			// section, has already put it in the open set, and a drop of a
			// closed bar leaves it closed.
			rebuilt();
			announce("Moved " + section_summary(moved) + " to position " + std::to_string(to + 1) + " of " +
			         std::to_string(count) + ".");
			return true;
		}

		void page_editor_screen::move_pressed(long long id, std::size_t to, std::string_view which)
		{
			// The press came from inside the section: it stays open whatever
			// the move's outcome.
			m_open_sections.insert(id);
			const std::string pressed{which};
			const auto        prefix = section_prefix(id);
			if(!move_section(id, to))
			{
				return;
			}
			// The focus stays on the button pressed, unless the move put
			// the section at the end that disables it.
			ui::focus_in_place({prefix + "-" + section_move_focus(pressed, to, m_sections.size())});
		}

		void page_editor_screen::drop_section(int from, int to, int build)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Lifted from a list an earlier build drew (a second drag sent
			// before the first's redraw arrived): its places are not these.
			if(build != m_build_serial)
			{
				report("This list changed since it was shown. Nothing was moved.");
				put_back_drag();
				return;
			}
			if(from < 0 || to < 0 || from == to || static_cast<std::size_t>(from) >= m_sections.size() ||
			   static_cast<std::size_t>(to) >= m_sections.size())
			{
				put_back_drag();
				return;
			}
			const auto id = m_sections[static_cast<std::size_t>(from)].id;
			if(!move_section(id, static_cast<std::size_t>(to)))
			{
				put_back_drag();
				return;
			}
			// The bar the drag lifted was rebuilt under the focus: its summary
			// takes it again in the same update, without scrolling.
			if(auto* const form = section_form_for(id); form != nullptr && form->block != nullptr)
			{
				ui::focus_selector_in_place("#" + section_prefix(id) + " > details > summary", form->block->parent());
			}
		}

		void page_editor_screen::put_back_drag()
		{
			// Nothing was redrawn: the section the browser lifted is still
			// outlined where it was (section_drag.js leaves the outline for
			// the redraw to take away). Its summary takes the focus back, then
			// the outline goes. A list redrawn since holds no outline, and
			// nothing is focused.
			ui::focus_selector_in_place("[data-section-list] > .is-drag-origin > details > summary", m_bridge);
			m_bridge->doJavaScript("document.querySelectorAll('[data-section-list] > .is-drag-origin')"
			                       ".forEach(function(e){e.classList.remove('is-drag-origin');});");
		}

		void page_editor_screen::section_toggled(const std::string& wrapper, int open)
		{
			// Only a section this list draws: anything else the browser
			// sends is nobody's.
			const auto found = std::ranges::find_if(
			  m_sections, [&wrapper](const section_form& form) { return section_prefix(form.id) == wrapper; });
			if(found == m_sections.end())
			{
				return;
			}
			if(open != 0)
			{
				m_open_sections.insert(found->id);
			}
			else
			{
				m_open_sections.erase(found->id);
			}
		}

		void page_editor_screen::open_section(long long id)
		{
			m_open_sections.insert(id);
			auto* const form = section_form_for(id);
			if(form == nullptr || form->block == nullptr)
			{
				return;
			}
			if(Wt::WApplication::instance()->environment().ajax())
			{
				// Opened in the browser, so nothing typed or chosen inside it
				// is redrawn.
				form->block->parent()->doJavaScript("{const d=document.querySelector('#" + section_prefix(id) +
				                                    " details');if(d){d.open=true;}}");
			}
			else
			{
				ui::set_disclosure_open(form->block, true);
			}
		}

		void page_editor_screen::mark_draggable(bool scripted)
		{
			const bool on = scripted && m_sections.size() >= 2 && may_draft(m_session);
			for(const auto& form: m_sections)
			{
				if(form.block != nullptr)
				{
					form.block->parent()->setAttributeValue("data-drag", on ? "on" : "off");
				}
			}
		}

		void page_editor_screen::enableAjax()
		{
			admin_shell::enableAjax();
			mark_draggable(true);
		}

		void page_editor_screen::discard_draft(int version)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = draft_write_refusal(m_session, "discarded"); !refusal.empty())
			{
				rebuilt();
				report(refusal);
				return;
			}
			// Tray photos the draft used stay in the tray (drafts spec §3).
			// Version-checked, as Publish is: a save that landed while the
			// question was open is not thrown away unseen.
			if(!m_drafts.discard(entity_kind::page, m_page_id, version) &&
			   m_drafts.find(entity_kind::page, m_page_id).has_value())
			{
				rebuilt();
				report("Someone saved this draft again, so it was not discarded.");
				return;
			}
			// Its review is over: the task archived, said there.
			admin::close(m_ctx, entity_kind::page, m_page_id, review_reason_discarded, m_session.user_id);
			// This person's changes were over the draft just discarded: they
			// go with it, rather than staying as a copy nothing could submit.
			m_frame->end_copy();
			rebuilt();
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
				rebuilt();
				report(refusal);
				return;
			}

			const auto current = m_content.find_page_by_id(m_page_id);
			if(!current.has_value())
			{
				report("This page no longer exists.");
				rebuilt();
				return;
			}

			// The last chance to record what the page was: delete_page cascades
			// to its sections, so after this call there is nothing left to
			// snapshot.
			const page_snapshot before{*current, m_content.load_sections(m_page_id)};
			const auto          summary = "Deleted the page '" + current->slug + "'";

			m_content.delete_page(m_page_id);
			m_revisions.record(entity_kind::page, m_page_id, to_json(before), m_session.user_id, summary);
			// Its draft goes with it: nothing could ever publish it. So does
			// everyone's working copy of it, which nobody could save or publish
			// either, and which would otherwise keep its images in use.
			m_drafts.discard(entity_kind::page, m_page_id);
			m_drafts.discard_unsaved_for_item(entity_kind::page, m_page_id);
			// Its submissions and sent-back mark too: a record of a page that
			// is gone. A failure is logged there and never undoes the delete.
			m_drafts.forget_item(entity_kind::page, m_page_id);
			// Its review task is archived: nothing is left to review.
			admin::close(m_ctx, entity_kind::page, m_page_id, review_reason_deleted, m_session.user_id);
			// A deleted page leaves the public nav in this tab now.
			nav_changed();
			// Its sections' places go with it, words and all (alt text per
			// use), once the page is gone: a removal that fails leaves stale
			// places nothing draws, and is said here rather than on the list.
			// Only the sections that show an image hold a place, so a page of
			// words alone writes nothing and reports nothing.
			std::vector<media::place_key> places;
			for(const auto& place: page_image_places(before))
			{
				places.push_back(place.place);
			}
			const auto left = remove_places(m_ctx, places);

			if(auto* const app = Wt::WApplication::instance(); app != nullptr && left.empty())
			{
				m_frame->mark_clean();
				app->setInternalPath(std::string{path_for(screen::pages)}, true);
				return;
			}
			report(left.empty() ? summary + "." : summary + ". " + left);
			rebuilt();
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
				rebuilt();
				report(refusal);
				return false;
			}
			if(!m_live.has_value() || !m_content.find_page_by_id(m_page_id).has_value())
			{
				report("This page no longer exists, so nothing was " + verb + ".");
				rebuilt();
				return false;
			}
			return true;
		}

		void page_editor_screen::start_publish()
		{
			if(!may_publish("published") || !stored_first("published"))
			{
				return;
			}

			// This person's copy is what the question describes, and the
			// confirm submits it, then publishes: asked about here, it is
			// checked as Submit checks it, but handed over only on Publish,
			// so a cancelled question leaves it private and the draft
			// untouched.
			const bool with_copy = m_frame->has_copy();
			if(with_copy && !submittable("Nothing was published"))
			{
				return;
			}
			if(!with_copy && !m_draft.has_value() && m_live->published)
			{
				report("There is nothing new to publish.");
				return;
			}
			// A copy replaces an unreadable draft when it is submitted.
			if(!with_copy && m_draft_unreadable)
			{
				report("The saved draft could not be read, so it cannot be published. Submit for review replaces it "
				       "with what this form shows.");
				return;
			}

			const auto pending = with_copy ? std::optional<draft_payload>{payload_now()} : std::nullopt;
			const auto preview = describe_publish(m_ctx, m_page_id, pending.has_value() ? &*pending : nullptr);
			// No draft: the page as it stands goes back on the site.
			// What the question describes is what may be published: a draft
			// saved before the press, where there was none, is refused.
			const auto version = std::optional<int>{m_draft.has_value() ? m_draft->version : expect_no_draft};
			m_frame->ask({.title         = "Publish page",
			              .question      = page_publish_question(m_live->published),
			              .confirm_label = "Publish",
			              .confirm_id    = "publish-confirm",
			              .action        = [this, version] { publish_now(version); },
			              .confirm_kind  = ui::button_kind::primary,
			              .details =
			                [this, preview](Wt::WContainerWidget* host) {
				                add_publish_details(host, preview, changes_path(entity_kind::page, m_live->slug, {}));
			                }});
		}

		void page_editor_screen::publish_now(std::optional<int> draft_version)
		{
			if(!may_publish("published") || !stored_first("published"))
			{
				return;
			}
			// The copy goes into the draft now, version-checked against the
			// draft the question described (submit_typing's save compares
			// with the draft this editor loaded, which is that one): Submit's
			// refusals, a stale copy or a draft saved since are said as at the
			// press, and nothing is published.
			const auto submitted =
			  submit_typing("Nothing was published",
			                "Your changes could not be submitted, so nothing was published. Try again in a moment.");
			if(!submitted.has_value())
			{
				return;
			}
			const auto expected =
			  *submitted && m_draft.has_value() ? std::optional<int>{m_draft->version} : draft_version;
			const auto old_slug = m_live.has_value() ? m_live->slug : std::string{};
			const auto result   = publish_page_draft(m_ctx, m_page_id, {}, expected);
			// Handed over, then not published: the person's changes are in
			// the draft now, which the form shows.
			const auto lead = *submitted ? std::string{"Your changes were submitted for review. "} : std::string{};
			switch(result.outcome)
			{
			case publish_outcome::published:
			case publish_outcome::albums_failed:
			case publish_outcome::places_failed:
			{
				// Published: any copy begun since (another tab's typing over
				// the draft just published) is over a draft that is gone now.
				m_frame->end_copy();
				// A new section drawn open stays open under the id the publish
				// gave it.
				for(const auto& [draft_id, live_id]: result.added_sections)
				{
					if(m_open_sections.erase(draft_id) != 0)
					{
						m_open_sections.insert(live_id);
					}
				}
				rebuilt();
				if(result.outcome == publish_outcome::published)
				{
					// What must still be acted on stays in place; the rest is a toast.
					announce(result.note.empty() ? result.message
					                             : result.message.substr(0, result.message.size() - result.note.size() - 1),
					         result.note);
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
					rebuilt();
				}
				report(lead + result.message);
				return;
			case publish_outcome::media_failed:
			case publish_outcome::content_failed:
				report(lead + result.message);
				return;
			}
		}

		void page_editor_screen::unpublish_now()
		{
			if(!may_publish("unpublished") || !stored_first("unpublished"))
			{
				return;
			}
			// This person's copy goes into the draft first, as Publish does:
			// an Unpublish moves the page on, which would leave the copy
			// stale. Typing Submit would refuse stops the Unpublish, with the
			// typing kept and the reason said.
			const auto saved = submit_typing("Nothing was unpublished",
			                                 "Your changes could not be submitted, so nothing was unpublished. Try "
			                                 "again in a moment.");
			if(!saved.has_value())
			{
				return;
			}
			const auto lead = *saved ? std::string{"Saved your changes to the draft. "} : std::string{};
			if(!unpublish_page(m_ctx, m_page_id))
			{
				rebuilt();
				report(lead + "The page could not be taken off the site. It may be off it already; this shows it as it "
				              "is now.");
				return;
			}
			rebuilt();
			announce(lead + "Unpublished. The page is off the site; it stays here, with its draft, and can be "
			                "published again.");
			nav_changed();
		}

	} // namespace

	std::string describe_page_change(const page_snapshot& before, const page_snapshot& after,
	                                 const std::vector<std::string>& also)
	{
		std::vector<std::string> changed;

		// Lowercase field names, and the same words the editor's labels use, so
		// a history row reads as a sentence about the form someone filled in.
		note_if_changed(changed, before.page.slug, after.page.slug, "slug");
		note_if_changed(changed, before.page.title, after.page.title, "title");
		note_if_changed(changed, before.page.nav_label, after.page.nav_label, "nav label");
		note_if_changed(changed, before.page.meta_description, after.page.meta_description, "meta description");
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
				   b.body != a.body || b.asset_key != a.asset_key || b.gallery_display != a.gallery_display)
				{
					changed.emplace_back("section content");
					break;
				}
			}
		}

		changed.insert(changed.end(), also.begin(), also.end());

		if(changed.empty())
		{
			// Never empty. A save that changed nothing is worth seeing: it is
			// the answer to "I edited this, why does it still look wrong".
			return "Saved with no changes";
		}

		return "Changed " + text::join_and(changed);
	}

	std::unique_ptr<Wt::WWidget> make_page_list(const render_context& ctx)
	{
		return std::make_unique<page_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_page_editor(const std::string& slug, const render_context& ctx,
	                                              std::optional<album_photo_ref> photo,
	                                              std::optional<std::string>     open_section)
	{
		const auto page = ctx.content.find_page(slug);
		if(!page.has_value())
		{
			return nullptr;
		}
		const bool asked = photo.has_value();
		auto screen      = std::make_unique<page_editor_screen>(*page, ctx, std::move(photo), std::move(open_section));
		if(asked && !screen->photo_found())
		{
			return nullptr;
		}
		return screen;
	}

	// ── pages_drop_bridge ────────────────────────────────────────────────────

	pages_drop_bridge::pages_drop_bridge()
	{
		setId("pages-drop-bridge");
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_drop_function();
		}
	}

	void pages_drop_bridge::define_drop_function()
	{
		Wt::WApplication::instance()->doJavaScript("window.ntrPagesDrop=function(p,i,b){" +
		                                           m_drop.createCall({"p", "i", "b"}) + "};");
	}

	void pages_drop_bridge::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_drop_function();
	}
} // namespace admin
