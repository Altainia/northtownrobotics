#include "admin/documents_admin.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <algorithm>
#include <charconv>
#include <expected>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "admin/revocation.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "documents/document_store.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/focus.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/render_context.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr std::string_view list_path      = "/admin/documents";
		constexpr std::string_view headings_path  = "/admin/documents/headings";
		constexpr std::string_view heading_form_id = "documents-heading-form";
		// What a refusal of administer_site says it may no longer do.
		constexpr std::string_view permission_phrase = "manage team documents";

		std::string heading_path(long long id) { return std::string{headings_path} + "/" + std::to_string(id); }
		std::string heading_delete_path(long long id) { return heading_path(id) + "/delete"; }
		std::string document_path(long long id) { return std::string{list_path} + "/" + std::to_string(id); }
		std::string document_delete_path(long long id) { return document_path(id) + "/delete"; }

		// A whole path segment as an id: digits only, no sign, no trailing
		// junk, never an exception on what a visitor typed.
		std::optional<long long> parse_id(std::string_view text)
		{
			if(text.empty() || !std::ranges::all_of(text, [](char c) { return c >= '0' && c <= '9'; }))
			{
				return std::nullopt;
			}
			long long  value  = 0;
			const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
			if(result.ec != std::errc{} || result.ptr != text.data() + text.size())
			{
				return std::nullopt;
			}
			return value;
		}

		documents_admin_deps deps_from(const render_context& ctx)
		{
			return documents_admin_deps{
			  .db            = *ctx.documents,
			  .media_dir     = ctx.media_dir,
			  .users         = ctx.users,
			  .session       = ctx.session,
			  .on_signed_out = ctx.on_signed_out,
			};
		}

		// The re-check every press runs before it acts: nullopt when the
		// sign-in has ended (the caller returns at once and does nothing
		// more), empty to go ahead, else the sentence to report.
		std::optional<std::string> press_refusal(documents_admin_deps& deps, const std::string& what_did_not_happen)
		{
			if(refresh_actor(deps.users, deps.session, deps.on_signed_out) == actor_state::signed_out)
			{
				return std::nullopt;
			}
			if(!auth::can(deps.session.capabilities, auth::capability::administer_site))
			{
				return access_changed_message(what_did_not_happen, std::string{permission_phrase});
			}
			return std::string{};
		}

		std::optional<documents::heading_entry> find_heading(documents::document_db& db, long long id)
		{
			for(auto& h: db.headings())
			{
				if(h.id == id)
				{
					return std::move(h);
				}
			}
			return std::nullopt;
		}

		bool heading_has_documents(documents::document_db& db, long long id)
		{
			return std::ranges::any_of(db.documents(), [id](const auto& d) { return d.heading_id == id; });
		}

		// Back to the list: a redirect without JavaScript, so the address
		// names the list it shows.
		void go_to_list()
		{
			auto* const app = Wt::WApplication::instance();
			if(app->environment().ajax())
			{
				app->setInternalPath(std::string{list_path}, true);
				return;
			}
			// Absolute: bookmarkUrl is relative to this page.
			app->redirect(app->makeAbsoluteUrl(ui::bookmark_url(std::string{list_path})));
		}

		Wt::WAnchor* add_back_link(Wt::WContainerWidget* parent)
		{
			auto* const back = parent->addNew<Wt::WAnchor>(ui::page_link(std::string{list_path}));
			ui::set_plain_text(back, "Back to documents");
			back->setId("documents-back");
			back->setStyleClass("documents-back");
			return back;
		}

		// A page link drawn as a button, for a control that opens a popup
		// with JavaScript and a page without.
		void add_link_button(Wt::WContainerWidget* parent, const std::string& label, const std::string& path,
		                     const std::string& id, ui::button_kind kind, ui::button_size size,
		                     const std::string& accessible_name)
		{
			auto* const link = parent->addNew<Wt::WAnchor>(ui::page_link(path));
			ui::set_plain_text(link, label);
			link->setId(id);
			ui::style_as_button(link, kind, size);
			if(!accessible_name.empty())
			{
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8(accessible_name));
			}
		}

		// The heading form, the popup's and the page's: the title field, Save
		// following the form, and Cancel (a close request) in the popup or
		// "Back to documents" on the page.
		form_field build_heading_form(Wt::WContainerWidget* parent, const std::string& title, bool is_new, bool popup,
		                              const std::string& summary_id, const std::function<void()>& on_save)
		{
			auto* const form = parent->addNew<Wt::WContainerWidget>();
			form->setStyleClass("documents-heading-form");
			ui::track_dirty(form, std::string{heading_form_id});

			auto edit = std::make_unique<Wt::WLineEdit>();
			edit->setAttributeValue("autocomplete", "off");
			auto* const raw   = edit.get();
			auto        field = add_form_field(form, "documents-heading-title", "Heading", std::move(edit), true);
			raw->setValueText(Wt::WString::fromUTF8(title));
			raw->enterPressed().connect([on_save] { on_save(); });

			auto* const actions = form->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("documents-form-actions");
			const std::string label = is_new ? "Add heading" : "Save heading";
			auto* const save = ui::add_button(actions, label, ui::button_kind::primary, "documents-heading-save");
			// Without JavaScript the page is one form: the browser's own
			// required check would stop the press before the server could say
			// what is missing in the site's words.
			save->setAttributeValue("formnovalidate", "formnovalidate");
			ui::follow_dirty(save, std::string{heading_form_id}, label, summary_id);
			save->clicked().connect([on_save] { on_save(); });

			if(popup)
			{
				auto* const cancel = ui::add_button(actions, "Cancel", ui::button_kind::secondary, "documents-heading-cancel");
				cancel->setAttributeValue("type", "button");
				cancel->setAttributeValue("data-dialog-action", "request-close");
			}
			else
			{
				add_back_link(actions);
			}
			return field;
		}

		ui::confirmation delete_document_question(const documents::document_entry& d)
		{
			return ui::confirmation{
			  .question     = "Delete " + d.title + "?",
			  .explanation  = "Members will no longer be able to download it.",
			  .safe_label   = "Cancel",
			  .action_label = "Delete document",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "documents-delete-document",
			  .must_type    = std::nullopt,
			  .on_confirm   = {},
			  .on_cancel    = {},
			  .details      = {},
			};
		}

		ui::confirmation delete_heading_question(const documents::heading_entry& h)
		{
			return ui::confirmation{
			  .question     = "Delete the heading " + h.title + "?",
			  .explanation  = "It has no documents under it, so nothing else is removed.",
			  .safe_label   = "Cancel",
			  .action_label = "Delete heading",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "documents-delete-heading",
			  .must_type    = std::nullopt,
			  .on_confirm   = {},
			  .on_cancel    = {},
			  .details      = {},
			};
		}

		// ── The no-JavaScript pages ─────────────────────────────────────────

		// /admin/documents/headings/new and /admin/documents/headings/<id>:
		// the popup's form as a page. A save goes back to the list.
		class heading_page: public Wt::WContainerWidget
		{
		public:
			heading_page(documents_admin_deps deps, std::optional<long long> id):
			  m_deps{std::move(deps)},
			  m_id{id}
			{
				setStyleClass("documents-page-form");
				m_status.attach(this, "documents-admin-summary");
				std::string title;
				if(m_id.has_value())
				{
					const auto heading = find_heading(m_deps.db, *m_id);
					if(!heading.has_value())
					{
						ui::add_paragraph(this, documents::heading_sentence_for(documents::document_error::heading_not_found))
						  ->setId("documents-gone");
						add_back_link(this);
						return;
					}
					title = heading->title;
				}
				m_field = build_heading_form(this, title, !m_id.has_value(), false, "documents-admin-summary",
				                             [this] { save(); });
			}

		private:
			void save()
			{
				if(m_field.control == nullptr)
				{
					return;
				}
				const auto refusal = press_refusal(m_deps, "saved");
				if(!refusal.has_value())
				{
					return;
				}
				if(!refusal->empty())
				{
					m_status.report(*refusal);
					return;
				}
				clear_field_error(m_field);
				const auto typed  = m_field.control->valueText().toUTF8();
				const auto result = m_id.has_value() ? m_deps.db.rename_heading(*m_id, typed)
				                                     : m_deps.db.add_heading(typed).transform([](long long) {});
				if(!result)
				{
					const auto sentence = documents::heading_sentence_for(result.error());
					if(result.error() == documents::document_error::empty_title)
					{
						set_field_error(m_field, sentence);
					}
					m_status.report(sentence);
					return;
				}
				go_to_list();
			}

			documents_admin_deps     m_deps;
			std::optional<long long> m_id;
			status_region            m_status;
			form_field               m_field;
		};

		// /admin/documents/<id>/delete and /admin/documents/headings/<id>/delete:
		// the popup's question in place, with its ids. Cancel and a delete go
		// back to the list; a refusal is said here.
		class delete_page: public Wt::WContainerWidget
		{
		public:
			delete_page(documents_admin_deps deps, long long id, bool heading):
			  m_deps{std::move(deps)},
			  m_id{id},
			  m_heading{heading}
			{
				setStyleClass("documents-page-form");
				m_status.attach(this, "documents-admin-summary");

				ui::confirmation question;
				if(m_heading)
				{
					const auto found = find_heading(m_deps.db, m_id);
					if(!found.has_value())
					{
						gone(documents::document_error::heading_not_found);
						return;
					}
					if(heading_has_documents(m_deps.db, m_id))
					{
						gone(documents::document_error::heading_not_empty);
						return;
					}
					question = delete_heading_question(*found);
				}
				else
				{
					const auto found = m_deps.db.find(m_id);
					if(!found.has_value())
					{
						gone(documents::document_error::not_found);
						return;
					}
					question = delete_document_question(*found);
				}
				question.on_confirm = [this](const std::string&) { confirm(); };
				question.on_cancel  = [] { go_to_list(); };
				ui::add_inline_confirmation(this, std::move(question));
			}

		private:
			void gone(documents::document_error e)
			{
				ui::add_paragraph(this, documents::heading_sentence_for(e))->setId("documents-gone");
				add_back_link(this);
			}

			void confirm()
			{
				const auto refusal = press_refusal(m_deps, "deleted");
				if(!refusal.has_value())
				{
					return;
				}
				if(!refusal->empty())
				{
					m_status.report(*refusal);
					return;
				}
				const auto result = m_heading ? m_deps.db.delete_heading(m_id)
				                              : documents::remove_document(m_deps.db, m_deps.media_dir, m_id);
				if(!result)
				{
					m_status.report(documents::heading_sentence_for(result.error()));
					return;
				}
				go_to_list();
			}

			documents_admin_deps m_deps;
			long long            m_id;
			bool                 m_heading;
			status_region        m_status;
		};
	} // namespace

	// ── documents_admin ──────────────────────────────────────────────────────

	documents_admin::documents_admin(documents_admin_deps deps):
	  m_deps{std::move(deps)}
	{
		setStyleClass("documents-admin");
		m_status.attach(this, "documents-admin-summary");
		m_status.live()->setId("documents-admin-live");

		ui::add_paragraph(this,
		                  "Files members download from their Documents page, under headings. Each document opens "
		                  "only for the roles ticked for it; coaches and admins can open every one.",
		                  "documents-admin-intro");

		m_list = addNew<Wt::WContainerWidget>();
		m_list->setId("documents-admin-list");

		auto* const actions = addNew<Wt::WContainerWidget>();
		actions->setStyleClass("documents-admin-actions");
		actions->addNew<ui::scripted_slot>(
		  [this](Wt::WContainerWidget* slot) {
			  auto* const add = ui::add_button(slot, "+ Add heading", ui::button_kind::secondary, "documents-add-heading");
			  add->clicked().connect([this] { open_heading_form(std::nullopt); });
			  m_add_heading = add;
		  },
		  [this](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "+ Add heading", std::string{headings_path} + "/new", "documents-add-heading",
			                  ui::button_kind::secondary, ui::button_size::normal, {});
			  m_add_heading = slot->widget(0);
		  });
		// The document form is the next task's: with JavaScript a popup, and
		// without, /admin/documents/new.
		actions->addNew<ui::scripted_slot>(
		  [this](Wt::WContainerWidget* slot) {
			  auto* const add = ui::add_button(slot, "+ Add document", ui::button_kind::primary, "documents-add");
			  add->clicked().connect([this] { open_document_form(std::nullopt); });
		  },
		  [](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "+ Add document", std::string{list_path} + "/new", "documents-add",
			                  ui::button_kind::primary, ui::button_size::normal, {});
		  });

		// Built once with the screen: a <dialog> is not a tag Wt can create
		// in an Ajax update.
		m_dialog  = addNew<ui::modal_dialog>("documents-heading-dialog", "Add a heading");
		m_confirm = addNew<ui::confirm_popup>("documents-confirm");

		reload();
	}

	void documents_admin::reload()
	{
		m_list->clear();
		m_heading_order.clear();
		m_document_order.clear();
		m_heading_of.clear();
		m_rename_buttons.clear();

		const auto headings = m_deps.db.headings();
		std::map<long long, std::vector<documents::document_entry>> under;
		for(auto& d: m_deps.db.documents())
		{
			m_document_order[d.heading_id].push_back(d.id);
			m_heading_of[d.id] = d.heading_id;
			under[d.heading_id].push_back(std::move(d));
		}

		if(headings.empty())
		{
			ui::add_paragraph(m_list, "No headings yet. Add a heading, then add documents under it.")
			  ->setId("documents-admin-empty");
			return;
		}
		for(std::size_t i = 0; i < headings.size(); ++i)
		{
			m_heading_order.push_back(headings[i].id);
			add_heading_section(headings[i], under[headings[i].id], i, headings.size());
		}
	}

	void documents_admin::add_heading_section(const documents::heading_entry&               heading,
	                                          const std::vector<documents::document_entry>& docs,
	                                          std::size_t index, std::size_t count)
	{
		const auto id      = heading.id;
		const auto key     = std::to_string(id);
		auto* const section = m_list->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setId("documents-heading-" + key);
		section->setStyleClass("documents-admin-heading");

		auto* const bar = section->addNew<Wt::WContainerWidget>();
		bar->setStyleClass("documents-admin-heading-bar");
		auto* const title = ui::add_heading(bar, "h2", heading.title);
		title->setId("documents-heading-name-" + key);
		section->setAttributeValue("aria-labelledby", "documents-heading-name-" + key);

		auto* const actions = bar->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("documents-admin-heading-actions");

		auto* const up = ui::add_button(actions, "Move up", ui::button_kind::secondary, "documents-heading-up-" + key,
		                                ui::button_size::small);
		ui::set_button_label(up, "Move up", heading.title);
		up->setDisabled(index == 0);
		up->clicked().connect([this, id] { move_heading(id, documents::move::up); });

		auto* const down = ui::add_button(actions, "Move down", ui::button_kind::secondary,
		                                  "documents-heading-down-" + key, ui::button_size::small);
		ui::set_button_label(down, "Move down", heading.title);
		down->setDisabled(index + 1 == count);
		down->clicked().connect([this, id] { move_heading(id, documents::move::down); });

		const auto rename_name = "Rename… " + heading.title;
		const auto delete_name = "Delete… " + heading.title;
		actions->addNew<ui::scripted_slot>(
		  [this, id, key, title = heading.title](Wt::WContainerWidget* slot) {
			  auto* const rename = ui::add_button(slot, "Rename…", ui::button_kind::secondary,
			                                      "documents-heading-rename-" + key, ui::button_size::small);
			  ui::set_button_label(rename, "Rename…", title);
			  rename->clicked().connect([this, id] { open_heading_form(id); });
			  m_rename_buttons[id] = rename;
		  },
		  [id, key, rename_name](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "Rename…", heading_path(id), "documents-heading-rename-" + key,
			                  ui::button_kind::secondary, ui::button_size::small, rename_name);
		  });
		actions->addNew<ui::scripted_slot>(
		  [this, id, key, title = heading.title](Wt::WContainerWidget* slot) {
			  auto* const remove = ui::add_button(slot, "Delete…", ui::button_kind::destructive,
			                                      "documents-heading-delete-" + key, ui::button_size::small);
			  ui::set_button_label(remove, "Delete…", title);
			  remove->clicked().connect([this, id] { ask_delete_heading(id); });
		  },
		  [id, key, delete_name](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "Delete…", heading_delete_path(id), "documents-heading-delete-" + key,
			                  ui::button_kind::destructive, ui::button_size::small, delete_name);
		  });

		if(docs.empty())
		{
			ui::add_paragraph(section, "No documents under this heading yet.", "documents-admin-none")
			  ->setId("documents-heading-empty-" + key);
			return;
		}
		auto* const rows = ui::add_scrolling_table(section, "Documents under " + heading.title,
		                                           {"Document", "Type and size", "Who can open it", "Actions"});
		for(std::size_t i = 0; i < docs.size(); ++i)
		{
			add_document_row(rows, docs[i], i, docs.size());
		}
	}

	void documents_admin::add_document_row(Wt::WContainerWidget* rows, const documents::document_entry& d,
	                                       std::size_t index, std::size_t count)
	{
		const auto id  = d.id;
		const auto key = std::to_string(id);
		auto* const row = ui::add_row(rows);
		row->setId("documents-row-" + key);

		ui::add_row_header(row, d.title);
		ui::add_cell(row, documents::type_and_size(d));

		auto* const roles = ui::add_data_cell(row, "documents-admin-roles");
		auto* const list  = roles->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("documents-role-list");
		for(const auto r: auth::all_roles)
		{
			if((d.roles & documents::role_bit(r)) != 0)
			{
				ui::add_tagged(list, "li", documents::audience_label(r), "documents-role");
			}
		}

		auto* const actions = ui::add_data_cell(row, "documents-admin-row-actions");
		auto* const up = ui::add_button(actions, "Move up", ui::button_kind::secondary, "documents-up-" + key,
		                                ui::button_size::small);
		ui::set_button_label(up, "Move up", d.title);
		up->setDisabled(index == 0);
		up->clicked().connect([this, id] { move_document(id, documents::move::up); });

		auto* const down = ui::add_button(actions, "Move down", ui::button_kind::secondary, "documents-down-" + key,
		                                  ui::button_size::small);
		ui::set_button_label(down, "Move down", d.title);
		down->setDisabled(index + 1 == count);
		down->clicked().connect([this, id] { move_document(id, documents::move::down); });

		const auto edit_name   = "Edit… " + d.title;
		const auto delete_name = "Delete… " + d.title;
		actions->addNew<ui::scripted_slot>(
		  [this, id, key, title = d.title](Wt::WContainerWidget* slot) {
			  auto* const edit = ui::add_button(slot, "Edit…", ui::button_kind::secondary, "documents-edit-" + key,
			                                    ui::button_size::small);
			  ui::set_button_label(edit, "Edit…", title);
			  edit->clicked().connect([this, id] { open_document_form(id); });
		  },
		  [id, key, edit_name](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "Edit…", document_path(id), "documents-edit-" + key, ui::button_kind::secondary,
			                  ui::button_size::small, edit_name);
		  });
		actions->addNew<ui::scripted_slot>(
		  [this, id, key, title = d.title](Wt::WContainerWidget* slot) {
			  auto* const remove = ui::add_button(slot, "Delete…", ui::button_kind::destructive,
			                                      "documents-delete-" + key, ui::button_size::small);
			  ui::set_button_label(remove, "Delete…", title);
			  remove->clicked().connect([this, id] { ask_delete_document(id); });
		  },
		  [id, key, delete_name](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "Delete…", document_delete_path(id), "documents-delete-" + key,
			                  ui::button_kind::destructive, ui::button_size::small, delete_name);
		  });
	}

	bool documents_admin::may_act(const std::string& what_did_not_happen)
	{
		const auto refusal = press_refusal(m_deps, what_did_not_happen);
		if(!refusal.has_value())
		{
			// Signed out: northtown_app has already moved the tab on and
			// retired this screen. Nothing more.
			return false;
		}
		if(!refusal->empty())
		{
			reload();
			m_status.report(*refusal);
			return false;
		}
		m_status.clear();
		return true;
	}

	void documents_admin::refocus_after_move(const std::string& prefix_up, const std::string& prefix_down,
	                                         const std::string& fallback, long long id, documents::move m,
	                                         const std::vector<long long>& order)
	{
		const auto found = std::ranges::find(order, id);
		if(found == order.end())
		{
			return;
		}
		const auto index = static_cast<std::size_t>(found - order.begin());
		const bool first = index == 0;
		const bool last  = index + 1 == order.size();
		const auto key   = std::to_string(id);
		std::string target;
		if(first && last)
		{
			target = fallback + key;
		}
		else if(m == documents::move::up)
		{
			target = (first ? prefix_down : prefix_up) + key;
		}
		else
		{
			target = (last ? prefix_up : prefix_down) + key;
		}
		ui::focus_in_place({target});
	}

	void documents_admin::move_heading(long long id, documents::move m)
	{
		if(!may_act("moved"))
		{
			return;
		}
		const auto result = m_deps.db.move_heading(id, m);
		reload();
		if(!result)
		{
			m_status.report(documents::heading_sentence_for(result.error()));
			return;
		}
		refocus_after_move("documents-heading-up-", "documents-heading-down-", "documents-heading-rename-", id, m,
		                   m_heading_order);
		const auto heading = find_heading(m_deps.db, id);
		m_status.announce("Moved " + (heading.has_value() ? heading->title : std::string{"the heading"}) +
		                  (m == documents::move::up ? " up." : " down."));
	}

	void documents_admin::move_document(long long id, documents::move m)
	{
		if(!may_act("moved"))
		{
			return;
		}
		const auto result = m_deps.db.move_document(id, m);
		reload();
		if(!result)
		{
			m_status.report(documents::sentence_for(result.error()));
			return;
		}
		const auto heading = m_heading_of.find(id);
		if(heading != m_heading_of.end())
		{
			refocus_after_move("documents-up-", "documents-down-", "documents-edit-", id, m,
			                   m_document_order[heading->second]);
		}
		const auto entry = m_deps.db.find(id);
		m_status.announce("Moved " + (entry.has_value() ? entry->title : std::string{"the document"}) +
		                  (m == documents::move::up ? " up." : " down."));
	}

	void documents_admin::open_heading_form(std::optional<long long> id)
	{
		if(!may_act("changed"))
		{
			return;
		}
		std::string title;
		if(id.has_value())
		{
			const auto heading = find_heading(m_deps.db, *id);
			if(!heading.has_value())
			{
				reload();
				m_status.report(documents::heading_sentence_for(documents::document_error::heading_not_found));
				return;
			}
			title = heading->title;
		}

		m_editing           = id;
		auto* const content = m_dialog->content();
		content->clear();
		// One new div, so everything below it is written as HTML.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		m_dialog_status.attach(holder, "documents-heading-dialog-summary", false);
		m_heading_title = build_heading_form(holder, title, !id.has_value(), true, "documents-heading-dialog-summary",
		                                     [this] { save_heading(); });
		m_dialog->set_title(id.has_value() ? "Rename heading" : "Add a heading");
		m_dialog->open();
		m_heading_title.control->setFocus();
	}

	void documents_admin::save_heading()
	{
		if(m_heading_title.control == nullptr || !m_dialog->is_open())
		{
			return;
		}
		const auto refusal = press_refusal(m_deps, "saved");
		if(!refusal.has_value())
		{
			return;
		}
		if(!refusal->empty())
		{
			m_dialog_status.report(*refusal);
			return;
		}
		m_dialog_status.clear();
		clear_field_error(m_heading_title);

		const auto typed = m_heading_title.control->valueText().toUTF8();
		long long  saved = m_editing.value_or(0);
		std::expected<void, documents::document_error> result;
		if(m_editing.has_value())
		{
			result = m_deps.db.rename_heading(*m_editing, typed);
		}
		else if(const auto added = m_deps.db.add_heading(typed); added)
		{
			saved = *added;
		}
		else
		{
			result = std::unexpected{added.error()};
		}

		if(!result)
		{
			const auto sentence = documents::heading_sentence_for(result.error());
			if(result.error() == documents::document_error::empty_title)
			{
				set_field_error(m_heading_title, sentence);
				m_dialog_status.report(sentence);
				return;
			}
			// The heading went while the popup was open: nothing here to
			// fix, so the popup closes and the list says why.
			reload();
			m_heading_title = form_field{};
			if(m_add_heading != nullptr)
			{
				m_dialog->return_focus_to(*m_add_heading);
			}
			m_dialog->close();
			m_status.report(sentence);
			return;
		}

		const bool added = !m_editing.has_value();
		reload();
		m_heading_title = form_field{};
		ui::mark_clean(std::string{heading_form_id});
		const auto rename = m_rename_buttons.find(saved);
		if(rename != m_rename_buttons.end() && rename->second != nullptr)
		{
			m_dialog->return_focus_to(*rename->second);
		}
		m_dialog->close();
		const auto title = text::trim_copy(typed);
		m_status.announce(added ? "Added the heading " + title + "." : "Renamed the heading to " + title + ".");
	}

	void documents_admin::ask_delete_heading(long long id)
	{
		if(!may_act("deleted"))
		{
			return;
		}
		const auto heading = find_heading(m_deps.db, id);
		if(!heading.has_value())
		{
			reload();
			m_status.report(documents::heading_sentence_for(documents::document_error::heading_not_found));
			return;
		}
		// Asked only of an empty heading: a question whose answer is always
		// "no" is worse than saying so at once.
		if(heading_has_documents(m_deps.db, id))
		{
			m_status.report(documents::heading_sentence_for(documents::document_error::heading_not_empty));
			return;
		}
		auto question       = delete_heading_question(*heading);
		question.on_confirm = [this, id, title = heading->title](const std::string&) {
			auto* const self = this;
			const auto  t    = title;
			self->delete_heading(id, t);
			self->m_confirm->focus_after(self->m_status, self->m_add_heading);
		};
		const auto* const opener = findById("documents-heading-delete-" + std::to_string(id));
		m_confirm->ask(std::move(question), opener != nullptr ? *opener : static_cast<const Wt::WWidget&>(*this));
	}

	void documents_admin::delete_heading(long long id, const std::string& title)
	{
		if(!may_act("deleted"))
		{
			return;
		}
		const auto result = m_deps.db.delete_heading(id);
		reload();
		if(!result)
		{
			m_status.report(documents::heading_sentence_for(result.error()));
			return;
		}
		m_status.announce("Deleted the heading " + title + ".");
	}

	void documents_admin::ask_delete_document(long long id)
	{
		if(!may_act("deleted"))
		{
			return;
		}
		const auto entry = m_deps.db.find(id);
		if(!entry.has_value())
		{
			reload();
			m_status.report(documents::sentence_for(documents::document_error::not_found));
			return;
		}
		auto question       = delete_document_question(*entry);
		question.on_confirm = [this, id, title = entry->title](const std::string&) {
			auto* const self = this;
			const auto  t    = title;
			self->delete_document(id, t);
			self->m_confirm->focus_after(self->m_status, self->m_add_heading);
		};
		const auto* const opener = findById("documents-delete-" + std::to_string(id));
		m_confirm->ask(std::move(question), opener != nullptr ? *opener : static_cast<const Wt::WWidget&>(*this));
	}

	void documents_admin::delete_document(long long id, const std::string& title)
	{
		if(!may_act("deleted"))
		{
			return;
		}
		const auto result = documents::remove_document(m_deps.db, m_deps.media_dir, id);
		reload();
		if(!result)
		{
			m_status.report(documents::sentence_for(result.error()));
			return;
		}
		m_status.announce("Deleted " + title + ".");
	}

	void documents_admin::open_document_form(std::optional<long long> id)
	{
		// The add and edit form is the next task's (#documents-dialog). Until
		// then the press only re-checks.
		(void)id;
		if(!may_act("changed"))
		{
			return;
		}
	}

	std::unique_ptr<Wt::WWidget> make_documents_screen(const std::string& path, const render_context& ctx)
	{
		if(ctx.documents == nullptr || (path != list_path && !path.starts_with(std::string{list_path} + "/")))
		{
			return nullptr;
		}
		const auto frame = [&ctx](const std::string& title) {
			return std::make_unique<admin_shell>(screen::documents, title, access_of(ctx.session));
		};

		if(path == list_path)
		{
			auto shell = frame("Documents");
			shell->body()->addNew<documents_admin>(deps_from(ctx));
			return shell;
		}

		const std::string_view rest = std::string_view{path}.substr(list_path.size() + 1);
		constexpr std::string_view headings = "headings/";
		constexpr std::string_view del      = "/delete";
		if(rest.starts_with(headings))
		{
			const auto tail = rest.substr(headings.size());
			if(tail == "new")
			{
				auto shell = frame("Add a heading");
				shell->body()->addNew<heading_page>(deps_from(ctx), std::nullopt);
				return shell;
			}
			if(tail.ends_with(del))
			{
				const auto id = parse_id(tail.substr(0, tail.size() - del.size()));
				if(!id.has_value())
				{
					return nullptr;
				}
				auto shell = frame("Delete a heading");
				shell->body()->addNew<delete_page>(deps_from(ctx), *id, true);
				return shell;
			}
			const auto id = parse_id(tail);
			if(!id.has_value())
			{
				return nullptr;
			}
			auto shell = frame("Rename heading");
			shell->body()->addNew<heading_page>(deps_from(ctx), *id);
			return shell;
		}
		if(rest.ends_with(del))
		{
			const auto id = parse_id(rest.substr(0, rest.size() - del.size()));
			if(!id.has_value())
			{
				return nullptr;
			}
			auto shell = frame("Delete a document");
			shell->body()->addNew<delete_page>(deps_from(ctx), *id, false);
			return shell;
		}
		return nullptr;
	}
} // namespace admin
