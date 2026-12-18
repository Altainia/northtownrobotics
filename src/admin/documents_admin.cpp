#include "admin/documents_admin.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WButtonGroup.h>
#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFileUpload.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WRadioButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "admin/admin_routes.hpp"
#include "admin/admin_shell.hpp"
#include "admin/document_highlight_form.hpp"
#include "admin/list_order.hpp"
#include "admin/revocation.hpp"
#include "admin/upload_form.hpp"
#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "attendance/team_clock.hpp"
#include "documents/document_store.hpp"
#include "documents/highlight.hpp"
#include "documents/link_address.hpp"
#include "media/file_types.hpp"
#include "media/request_limit.hpp"
#include "tasks/attachment_limits.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/disclosure.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_switch.hpp"
#include "widgets/icons.hpp"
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
		constexpr std::string_view list_path       = "/admin/documents";
		constexpr std::string_view headings_path   = "/admin/documents/headings";
		constexpr std::string_view heading_form_id = "documents-heading-form";
		// The document form's id, and its dirty-form id.
		constexpr std::string_view document_form_id = "documents-form";
		constexpr std::string_view no_heading_yet   = "Add a heading first.";
		constexpr std::string_view upload_note =
		  "Files are shared exactly as uploaded, including any location a camera saved in a photo.";
		// Beside a link's address: its roles only hide it.
		constexpr std::string_view link_note =
		  "Who can open it only hides this link on Documents. Anyone with the address can still open the page.";
		// The Type cell: a file's type and size, or "Link, <host>" ("Link"
		// alone when no host can be read).
		std::string type_cell(const documents::document_entry& d)
		{
			if(!d.is_link())
			{
				return documents::type_and_size(d);
			}
			const auto host = documents::meta_line(d);
			return host == "Link" ? host : "Link, " + host;
		}
		// What a refusal of administer_site says it may no longer do.
		constexpr std::string_view permission_phrase = "manage team documents";

		// Move up or Move down, an icon button in a row's (or a heading's)
		// stack: named "Move <title> up", showing "Move up".
		Wt::WPushButton* add_move_button(Wt::WContainerWidget* stack, documents::move m, const std::string& title,
		                                 const std::string& id, bool disabled)
		{
			const bool  up = m == documents::move::up;
			auto* const button =
			  ui::add_icon_button(stack, up ? ui::icon::chevron_up : ui::icon::chevron_down,
			                      "Move " + title + (up ? " up" : " down"), up ? "Move up" : "Move down");
			button->setId(id);
			// add_icon_button's type="button" posts nothing in a page without
			// JavaScript, where these post as they always have.
			button->setAttributeValue("type", "submit");
			button->setDisabled(disabled);
			return button;
		}

		std::string heading_path(long long id)
		{
			return std::string{headings_path} + "/" + std::to_string(id);
		}
		std::string heading_delete_path(long long id)
		{
			return heading_path(id) + "/delete";
		}
		std::string document_path(long long id)
		{
			return std::string{list_path} + "/" + std::to_string(id);
		}
		std::string document_delete_path(long long id)
		{
			return document_path(id) + "/delete";
		}
		std::string document_highlight_path(long long id)
		{
			return document_path(id) + "/highlight";
		}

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
			  .formats       = ctx.formats,
			  .carry_notice  = ctx.carry_notice,
			};
		}

		std::optional<std::string> press_refusal(documents_admin_deps& deps, const std::string& what_did_not_happen)
		{
			return documents_press_refusal(deps, what_did_not_happen);
		}

		// The team's zone a highlight's days are counted in; null for UTC.
		const std::chrono::time_zone* highlight_zone()
		{
			return attendance::team_zone().value_or(nullptr);
		}

		// When a highlight now running ends, for the coach: "until Mar 6" (the
		// last day it runs through) or "indefinitely".
		std::string highlight_end_words(const documents::document_entry& d, const display::date_format& formats)
		{
			if(!d.highlight_until.isValid())
			{
				return "indefinitely";
			}
			const auto zone  = highlight_zone();
			const auto until = std::chrono::time_point_cast<std::chrono::seconds>(d.highlight_until.toTimePoint());
			const auto last  = documents::last_day_of(until, zone);
			const auto today = documents::today_in(
			  std::chrono::time_point_cast<std::chrono::seconds>(std::chrono::system_clock::now()), zone);
			return "until " + display::short_date(last, formats, last.year() != today.year());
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

			auto* const actions = ui::add_form_actions(form);
			if(popup)
			{
				auto* const cancel =
				  ui::add_button(actions, "Cancel", ui::button_kind::secondary, "documents-heading-cancel");
				cancel->setAttributeValue("type", "button");
				cancel->setAttributeValue("data-dialog-action", "request-close");
			}
			else
			{
				ui::style_as_button(add_back_link(actions), ui::button_kind::secondary);
			}

			const std::string label = is_new ? "Add heading" : "Save heading";
			auto* const       save  = ui::add_button(actions, label, ui::button_kind::primary, "documents-heading-save");
			// Without JavaScript the page is one form: the browser's own
			// required check would stop the press before the server could say
			// what is missing in the site's words.
			save->setAttributeValue("formnovalidate", "formnovalidate");
			ui::follow_dirty(save, std::string{heading_form_id}, label, summary_id);
			save->clicked().connect([on_save] { on_save(); });
			return field;
		}

		ui::confirmation delete_document_question(const documents::document_entry& d)
		{
			return ui::confirmation{
			  .question     = "Delete " + d.title + "?",
			  .explanation  = d.is_link() ? "Members will no longer see this link. The page it points to is not changed."
			                              : "Members will no longer be able to download it.",
			  .safe_label   = "Cancel",
			  .action_label = d.is_link() ? "Delete link" : "Delete document",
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
			heading_page(documents_admin_deps deps, std::optional<long long> id): m_deps{std::move(deps)}, m_id{id}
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
				m_field =
				  build_heading_form(this, title, !m_id.has_value(), false, "documents-admin-summary", [this] { save(); });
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
			  m_deps{std::move(deps)}, m_id{id}, m_heading{heading}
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

	std::optional<std::string> documents_press_refusal(documents_admin_deps& deps,
	                                                   const std::string&    what_did_not_happen)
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

	// ── document_form ────────────────────────────────────────────────────────

	document_form::document_form(documents_admin_deps deps, options opts):
	  m_deps{std::move(deps)}, m_options{std::move(opts)}
	{
		setStyleClass("documents-form");
		const auto                               headings = m_deps.db.headings();
		std::optional<documents::document_entry> editing;
		if(m_options.editing.has_value())
		{
			editing = m_deps.db.find(*m_options.editing);
			if(!editing.has_value())
			{
				m_sentence = documents::sentence_for(documents::document_error::not_found);
				return;
			}
		}
		if(headings.empty())
		{
			m_sentence = std::string{no_heading_yet};
			return;
		}
		m_ready = true;

		ui::track_dirty(this, std::string{document_form_id});
		m_status.attach(this, m_options.summary_id, false);

		m_editing_link = editing.has_value() && editing->is_link();
		if(m_editing_link)
		{
			add_link_part(this, editing->url);
		}
		if(!editing.has_value())
		{
			// A file or a link: one choice, then each one's part. With
			// scripts the stylesheet shows the chosen part alone; without,
			// both are drawn and deliver() reads only the chosen one.
			auto* const source = addNew<Wt::WContainerWidget>();
			source->setHtmlTagName("fieldset");
			source->setId("documents-source");
			source->setStyleClass("field documents-source");
			ui::add_tagged(source, "legend", "What to add");
			m_source          = std::make_shared<Wt::WButtonGroup>();
			const auto option = [this, source](const std::string& id, const std::string& words) {
				auto* const row = source->addNew<Wt::WContainerWidget>();
				row->setStyleClass("documents-source-option");
				auto* const button = row->addNew<Wt::WRadioButton>();
				button->setId(id);
				m_source->addButton(button);
				auto* const label = row->addNew<Wt::WLabel>();
				ui::set_plain_text(label, words);
				label->setBuddy(button);
				return button;
			};
			auto* const file_choice = option("documents-source-file", "A file");
			m_source_link           = option("documents-source-link", "A link");
			m_source->setCheckedButton(file_choice);

			auto* const file_part = addNew<Wt::WContainerWidget>();
			file_part->setId("documents-file-part");
			file_part->setStyleClass("documents-source-part");

			// WFileUpload is not a WFormWidget, so add_form_field cannot label
			// it; a <label> around it does, whatever element its Ajax upgrade
			// puts the real <input> in (upload_form.cpp says why at length).
			// The label and its circled "?" side by side: the "?" is never
			// inside the <label> (a button in a <label> would be what it
			// labels).
			auto* const file_field = file_part->addNew<Wt::WContainerWidget>();
			file_field->setStyleClass("documents-file-field");
			auto* const group = file_field->addNew<Wt::WContainerWidget>();
			group->setHtmlTagName("label");
			group->setStyleClass("field");
			// Named first: the scripts below capture its id.
			group->setId("documents-file-group");
			// document_form.js fills the Title from the chosen file's name.
			group->setAttributeValue("data-fills-title", "documents-title");
			auto* const caption = group->addNew<Wt::WText>("File");
			caption->setStyleClass("field-caption");
			m_file = group->addNew<Wt::WFileUpload>();
			m_file->setId("documents-file");
			// The types and the size limit behind the "?", and in the
			// control's description (hide_upload_iframe carries it onto the
			// real <input> under Ajax).
			ui::add_help_button(file_field, "documents-file", "File",
			                    media::kind_list(media::file_kinds, ", ") + " or an image (" +
			                      media::kind_list(media::image_file_kinds, ", ") + "), up to " +
			                      std::to_string(tasks::attachment_ceiling_mb()) + " MB.");
			m_file->setAttributeValue("aria-describedby", "documents-file-help-text");
			hide_upload_iframe(group, m_file);

			ui::add_paragraph(file_part, std::string{upload_note}, "field-help")->setId("documents-upload-note");
			m_file_error = file_part->addNew<Wt::WText>();
			m_file_error->setTextFormat(Wt::TextFormat::Plain);
			m_file_error->setId("documents-file-error");
			m_file_error->setInline(false);
			m_file_error->setStyleClass("field-error");
			// A scripted_slot, so /admin/documents/new loaded as plain HTML
			// gains the preview when the page upgrades; without scripts there
			// is nothing to say in its place.
			file_part->addNew<ui::scripted_slot>(
			  [group](Wt::WContainerWidget* slot) { add_upload_preview(slot, group, "documents-file"); },
			  [](Wt::WContainerWidget*) {});

			m_file->changed().connect([this] { m_file_chosen = true; });
			m_file->uploaded().connect([this] { uploaded(); });
			m_file->fileTooLarge().connect([this](::int64_t) { server_refused(); });

			add_link_part(this, {});
		}

		auto title = std::make_unique<Wt::WLineEdit>();
		title->setAttributeValue("autocomplete", "off");
		auto* const title_edit = title.get();
		m_title                = add_form_field(this, "documents-title", "Title", std::move(title), true);
		if(editing.has_value())
		{
			title_edit->setValueText(Wt::WString::fromUTF8(editing->title));
		}

		auto description = std::make_unique<Wt::WLineEdit>();
		description->setAttributeValue("autocomplete", "off");
		auto* const description_edit = description.get();
		m_description =
		  add_form_field(this, "documents-description", "Description (optional)", std::move(description), false);
		if(editing.has_value())
		{
			description_edit->setValueText(Wt::WString::fromUTF8(editing->description));
		}

		auto        combo  = std::make_unique<Wt::WComboBox>();
		auto* const select = combo.get();
		m_heading          = add_form_field(this, "documents-heading-select", "Heading", std::move(combo), false);
		fill_headings(select, headings, editing.has_value() ? std::optional{editing->heading_id} : m_options.heading);

		m_roles = addNew<Wt::WContainerWidget>();
		m_roles->setHtmlTagName("fieldset");
		m_roles->setId("documents-roles");
		m_roles->setStyleClass("field documents-roles");
		m_roles->setAttributeValue("aria-describedby", "documents-roles-error");
		ui::add_tagged(m_roles, "legend", "Who can open it");
		// All and None: document_form.js ticks or unticks the five in the
		// browser, as typing. Only with scripts and nothing in their place: a
		// post without them would lose a file already chosen on Add, so a
		// visitor without scripts ticks the five.
		m_roles->addNew<ui::scripted_slot>(
		  [](Wt::WContainerWidget* slot) {
			  const auto [all, none] = ui::add_button_pair(slot, "Select roles", "All", "None", "documents-roles");
			  all->setAttributeValue("data-roles-set", "all");
			  none->setAttributeValue("data-roles-set", "none");
		  },
		  [](Wt::WContainerWidget*) {});
		for(const auto r: auth::all_roles)
		{
			auto* const row = m_roles->addNew<Wt::WContainerWidget>();
			row->setStyleClass("documents-role-option");
			auto* const box = row->addWidget(std::make_unique<ui::form_switch>());
			box->setId("documents-role-" + std::string{auth::to_string(r)});
			box->setChecked(editing.has_value() && (editing->roles & documents::role_bit(r)) != 0);
			auto* const label = row->addNew<Wt::WLabel>();
			ui::set_plain_text(label, std::string{documents::audience_label(r)});
			label->setBuddy(box);
			m_role_boxes.emplace_back(r, box);
		}
		m_roles_error = m_roles->addNew<Wt::WText>();
		m_roles_error->setTextFormat(Wt::TextFormat::Plain);
		m_roles_error->setId("documents-roles-error");
		m_roles_error->setInline(false);
		m_roles_error->setStyleClass("field-error");

		auto* const actions = ui::add_form_actions(this);
		if(m_options.popup)
		{
			auto* const cancel = ui::add_button(actions, "Cancel", ui::button_kind::secondary, "documents-cancel");
			cancel->setAttributeValue("type", "button");
			cancel->setAttributeValue("data-dialog-action", "request-close");
		}
		else
		{
			ui::style_as_button(add_back_link(actions), ui::button_kind::secondary);
		}

		const std::string label = editing.has_value() ? "Save document" : "Add document";
		auto* const       save  = ui::add_button(actions, label, ui::button_kind::primary, "documents-save");
		// Without JavaScript the page is one form: the browser's own required
		// check would stop the press before the server could say what is
		// missing in the site's words.
		save->setAttributeValue("formnovalidate", "formnovalidate");
		ui::follow_dirty(save, std::string{document_form_id}, label, m_options.summary_id);
		save->clicked().connect([this] { press_save(); });
	}

	void document_form::add_link_part(Wt::WContainerWidget* parent, const std::string& url)
	{
		auto* const part = parent->addNew<Wt::WContainerWidget>();
		part->setId("documents-link-part");
		part->setStyleClass("documents-source-part");
		// No type="url": the browser's own check would stop the press before
		// the server could say what is wrong in the site's words.
		auto address = std::make_unique<Wt::WLineEdit>();
		address->setAttributeValue("autocomplete", "off");
		address->setAttributeValue("inputmode", "url");
		address->setValueText(Wt::WString::fromUTF8(url));
		// Not marked "(required)": without scripts it is drawn beside the
		// file's part, where it is not required, and deliver() says "Enter the
		// link's address." when a link is saved without one.
		m_url = add_form_field(part, "documents-url", "Address", std::move(address), false);
		ui::add_paragraph(part, std::string{link_note}, "field-help")->setId("documents-url-note");
		m_url.control->setAttributeValue("aria-describedby", "documents-url-note documents-url-error");
	}

	bool document_form::adding_link() const
	{
		return !m_options.editing.has_value() && m_source != nullptr && m_source_link != nullptr &&
		       m_source->checkedButton() == m_source_link;
	}

	std::string document_form::read_spool()
	{
		if(m_file == nullptr || m_file->empty())
		{
			return {};
		}
		return text::read_file(m_file->spoolFileName()).value_or(std::string{});
	}

	void document_form::fill_headings(Wt::WComboBox* select, const std::vector<documents::heading_entry>& headings,
	                                  std::optional<long long> selected)
	{
		select->clear();
		m_heading_ids.clear();
		int current = 0;
		for(const auto& h: headings)
		{
			if(selected.has_value() && h.id == *selected)
			{
				current = static_cast<int>(m_heading_ids.size());
			}
			m_heading_ids.push_back(h.id);
			select->addItem(Wt::WString::fromUTF8(h.title));
		}
		select->setCurrentIndex(headings.empty() ? -1 : current);
	}

	void document_form::press_save()
	{
		if(!m_ready)
		{
			return;
		}
		// A link sends no file, even one chosen in the hidden file part.
		if(m_file == nullptr || adding_link())
		{
			deliver({}, {});
			return;
		}
		// With JavaScript the file is sent now, and uploaded() delivers it.
		// Without, it came with this post (Wt sets a WFileUpload's files
		// before it runs the click), so it is here already.
		if(Wt::WApplication::instance()->environment().ajax() && (m_file_chosen || !m_file->empty()))
		{
			m_awaiting_upload = true;
			m_file->upload();
			return;
		}
		deliver(m_file->empty() ? std::string{} : m_file->clientFileName().toUTF8(), read_spool());
	}

	void document_form::uploaded()
	{
		// Without JavaScript uploaded() fires while the post's values are
		// still being set, before Save's click: that click delivers.
		if(!m_awaiting_upload)
		{
			return;
		}
		m_awaiting_upload = false;
		deliver(m_file->empty() ? std::string{} : m_file->clientFileName().toUTF8(), read_spool());
	}

	void document_form::server_refused()
	{
		// Over max-request-size: Wt refused the request before any of it
		// arrived, so the signal carries a size and no name.
		m_awaiting_upload   = false;
		const auto sentence = media::server_refused_sentence("uploaded");
		clear_errors();
		set_file_error(sentence);
		m_status.report(sentence);
	}

	void document_form::clear_errors()
	{
		m_status.clear();
		clear_field_error(m_title);
		clear_field_error(m_heading);
		m_roles_error->setText("");
		m_roles->removeStyleClass("has-error");
		if(m_file_error != nullptr)
		{
			m_file_error->setText("");
		}
		if(m_url.control != nullptr)
		{
			clear_field_error(m_url);
		}
	}

	void document_form::set_roles_error(const std::string& sentence)
	{
		m_roles_error->setText(Wt::WString::fromUTF8(sentence));
		m_roles->addStyleClass("has-error");
	}

	void document_form::set_file_error(const std::string& sentence)
	{
		if(m_file_error != nullptr)
		{
			m_file_error->setText(Wt::WString::fromUTF8(sentence));
		}
	}

	void document_form::deliver(const std::string& client_filename, const std::string& bytes)
	{
		if(!m_ready)
		{
			return;
		}
		const bool adding  = !m_options.editing.has_value();
		const auto refusal = press_refusal(m_deps, adding ? "added" : "saved");
		if(!refusal.has_value())
		{
			// Signed out: the screen is retired. Nothing more.
			return;
		}
		clear_errors();
		if(!refusal->empty())
		{
			m_status.report(*refusal);
			return;
		}

		std::vector<std::string> refusals;
		const auto               title = m_title.control->valueText().toUTF8();
		if(text::is_blank(title))
		{
			const auto sentence = documents::sentence_for(documents::document_error::empty_title);
			set_field_error(m_title, sentence);
			refusals.push_back(sentence);
		}
		documents::role_set roles = 0;
		for(const auto& [r, box]: m_role_boxes)
		{
			if(box->isChecked())
			{
				roles |= documents::role_bit(r);
			}
		}
		if(roles == 0)
		{
			const auto sentence = documents::sentence_for(documents::document_error::no_roles);
			set_roles_error(sentence);
			refusals.push_back(sentence);
		}
		const auto               index = static_cast<Wt::WComboBox*>(m_heading.control)->currentIndex();
		std::optional<long long> heading;
		if(index >= 0 && static_cast<std::size_t>(index) < m_heading_ids.size())
		{
			heading = m_heading_ids[static_cast<std::size_t>(index)];
		}
		else
		{
			const std::string sentence = "Choose a heading.";
			set_field_error(m_heading, sentence);
			refusals.push_back(sentence);
		}

		// A link, added or edited: its address, completed. A file's checks
		// are not run for one.
		const bool  link = m_editing_link || adding_link();
		std::string url;
		if(link)
		{
			const auto address = documents::link_address_from(m_url.control->valueText().toUTF8());
			if(address)
			{
				url = *address;
			}
			else
			{
				const auto sentence = std::string{documents::address_sentence(address.error())};
				set_field_error(m_url, sentence);
				refusals.push_back(sentence);
			}
		}

		std::optional<documents::accepted_document> accepted;
		if(adding && !link)
		{
			const auto                                               limit_mb = tasks::attachment_ceiling_mb();
			std::expected<documents::accepted_document, std::string> file =
			  std::unexpected{"This file is larger than the limit of " + std::to_string(limit_mb) + " MB."};
			if(bytes.size() <= limit_mb * tasks::bytes_per_mb || text::is_blank(client_filename))
			{
				file = documents::accept_document(client_filename, bytes);
			}
			if(file)
			{
				accepted = std::move(*file);
			}
			else
			{
				set_file_error(file.error());
				refusals.push_back(file.error());
			}
		}
		if(!refusals.empty())
		{
			m_status.report(text::join(refusals, " "));
			return;
		}

		const documents::document_fields fields{
		  .heading_id  = *heading,
		  .title       = title,
		  .description = text::trim_copy(m_description.control->valueText().toUTF8()),
		  .roles       = roles,
		  .url         = url,
		};
		if(link)
		{
			// What is stored, back in the field: a bare host gains https://.
			m_url.control->setValueText(Wt::WString::fromUTF8(url));
		}
		std::expected<long long, documents::document_error> result = std::unexpected{documents::document_error::busy};
		if(adding && link)
		{
			result = m_deps.db.insert_link(fields, m_deps.session.user_id);
		}
		else if(adding)
		{
			result = documents::add_document(m_deps.db, m_deps.media_dir,
			                                 documents::new_document{.fields          = fields,
			                                                         .client_filename = accepted->display_name,
			                                                         .uploaded_by     = m_deps.session.user_id},
			                                 *accepted);
		}
		else
		{
			const auto id = *m_options.editing;
			result = m_deps.db.update_document(id, fields, m_deps.session.user_id, Wt::WDateTime::currentDateTime())
			           .transform([id] { return id; });
		}

		if(!result)
		{
			const auto sentence = documents::sentence_for(result.error());
			if(result.error() == documents::document_error::not_found)
			{
				if(m_options.gone)
				{
					// Last: the receiver may close the popup holding this form.
					m_options.gone(sentence);
					return;
				}
				m_status.report(sentence);
				return;
			}
			if(result.error() == documents::document_error::heading_not_found)
			{
				// Offered again from what is there now, so the select no
				// longer holds the heading another session deleted.
				fill_headings(static_cast<Wt::WComboBox*>(m_heading.control), m_deps.db.headings(), std::nullopt);
				set_field_error(m_heading, sentence);
			}
			m_status.report(sentence);
			return;
		}

		ui::mark_clean(std::string{document_form_id});
		const auto saved = text::trim_copy(title);
		if(m_options.saved)
		{
			// Last, as gone above.
			m_options.saved((adding ? "Added " : "Saved ") + saved + ".", *result);
		}
	}

	namespace
	{
		// /admin/documents/new and /admin/documents/<id>: the popup's form as
		// a page. A save goes back to the list.
		class document_page: public Wt::WContainerWidget
		{
		public:
			document_page(documents_admin_deps deps, std::optional<long long> id,
			              std::optional<long long> heading = std::nullopt)
			{
				setStyleClass("documents-page-form");
				auto* const form =
				  addNew<document_form>(std::move(deps), document_form::options{
				                                           .editing    = id,
				                                           .heading    = heading,
				                                           .popup      = false,
				                                           .summary_id = "documents-admin-summary",
				                                           .saved = [](const std::string&, long long) { go_to_list(); },
				                                           .gone  = {},
				                                         });
				if(!form->ready())
				{
					const auto sentence = form->sentence();
					removeWidget(form);
					ui::add_paragraph(this, sentence)->setId("documents-gone");
					add_back_link(this);
				}
			}
		};

		// /admin/documents/<id>/highlight: the popup's form as a page, under
		// its heading. A save goes back to the list, which says what was
		// done (render_context::carry_notice) and focuses the row's control.
		class highlight_page: public Wt::WContainerWidget
		{
		public:
			highlight_page(documents_admin_deps deps, long long id)
			{
				setStyleClass("documents-page-form");
				auto        carry = deps.carry_notice;
				auto* const form  = addNew<document_highlight_form>(
          std::move(deps),
          document_highlight_form::options{
				     .document   = id,
				     .popup      = false,
				     .summary_id = "documents-admin-summary",
				     .zone       = highlight_zone(),
				     .saved =
              [carry, id](const std::string& sentence) {
                if(carry)
                {
                  carry({.text = sentence, .focus_id = "documents-highlight-" + std::to_string(id), .note = {}});
                }
                // As northtown_app::navigate_now: marked new but not
                // rendered, so a post without JavaScript is answered
                // with a 302 to the list, in this session, which
                // keeps the carried notice.
                auto* const app = Wt::WApplication::instance();
                app->setInternalPath(std::string{list_path}, false);
                app->internalPathChanged().emit(app->internalPath());
              },
				     .gone = {},
          });
				if(!form->ready())
				{
					const auto sentence = form->sentence();
					removeWidget(form);
					ui::add_paragraph(this, sentence)->setId("documents-gone");
					add_back_link(this);
					return;
				}
				auto* const heading = insertNew<Wt::WText>(0);
				heading->setTextFormat(Wt::TextFormat::Plain);
				heading->setText(Wt::WString::fromUTF8(form->heading()));
				heading->setHtmlTagName("h2");
				heading->setInline(false);
				heading->setId("documents-highlight-heading");
			}
		};
	} // namespace

	// ── documents_drop_bridge ────────────────────────────────────────────────

	documents_drop_bridge::documents_drop_bridge()
	{
		setId("documents-drop-bridge");
		if(Wt::WApplication::instance()->environment().ajax())
		{
			define_drop_function();
		}
	}

	void documents_drop_bridge::define_drop_function()
	{
		Wt::WApplication::instance()->doJavaScript(
		  "window.ntrDocumentsDrop=function(d,h,i,b){" + m_drop.createCall({"d", "h", "i", "b"}) +
		  "};window.ntrHeadingsDrop=function(h,i,b){" + m_headings_drop.createCall({"h", "i", "b"}) +
		  "};window.ntrHeadingToggle=function(f,o){" + m_toggle.createCall({"f", "o"}) +
		  "};if(window.ntrToggleFlush){window.ntrToggleFlush();}");
	}

	void documents_drop_bridge::enableAjax()
	{
		Wt::WContainerWidget::enableAjax();
		define_drop_function();
	}

	// ── documents_admin ──────────────────────────────────────────────────────

	documents_admin::documents_admin(documents_admin_deps deps): m_deps{std::move(deps)}
	{
		setStyleClass("documents-admin");
		m_status.attach(this, "documents-admin-summary");

		ui::add_paragraph(this,
		                  "Files members download from their Documents page, under headings. Each document opens "
		                  "only for the roles ticked for it; coaches and admins can open every one.",
		                  "documents-admin-intro");

		// What a grip does, named by each grip's aria-describedby: with
		// scripts only, as the grips are.
		addNew<ui::scripted_slot>(
		  [](Wt::WContainerWidget* slot) {
			  ui::add_paragraph(slot, "Drag to move it, or press Space or Enter, then the arrow keys.",
			                    "visually-hidden")
			    ->setId("documents-grip-help");
		  },
		  [](Wt::WContainerWidget*) {});

		m_list = addNew<Wt::WContainerWidget>();
		m_list->setId("documents-admin-list");

		auto* const actions = addNew<Wt::WContainerWidget>();
		actions->setStyleClass("documents-admin-actions");
		actions->addNew<ui::scripted_slot>(
		  [this](Wt::WContainerWidget* slot) {
			  auto* const add =
			    ui::add_button(slot, "+ Add heading", ui::button_kind::secondary, "documents-add-heading");
			  add->clicked().connect([this] { open_heading_form(std::nullopt); });
			  m_add_heading = add;
		  },
		  [this](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "+ Add heading", std::string{headings_path} + "/new", "documents-add-heading",
			                  ui::button_kind::secondary, ui::button_size::normal, {});
			  m_add_heading = slot->widget(0);
		  });
		// Built once with the screen: a <dialog> is not a tag Wt can create
		// in an Ajax update.
		m_dialog           = addNew<ui::modal_dialog>("documents-heading-dialog", "Add a heading");
		m_confirm          = addNew<ui::confirm_popup>("documents-confirm");
		m_document_dialog  = addNew<ui::modal_dialog>("documents-dialog", "Add a document");
		m_highlight_dialog = addNew<ui::modal_dialog>("documents-highlight-dialog", "Highlight");
		auto* const bridge = addNew<documents_drop_bridge>();
		bridge->dropped().connect(this,
		                          [this](const std::string& doc, const std::string& heading, int index,
		                                 const std::string& build) { drop_document(doc, heading, index, build); });
		bridge->headings_dropped().connect(this,
		                                   [this](const std::string& heading, int index, const std::string& build) {
			                                   drop_heading(heading, index, build);
		                                   });
		bridge->heading_toggled().connect(this,
		                                  [this](const std::string& fold, int open) { heading_toggled(fold, open); });

		reload();
	}

	void documents_admin::reload()
	{
		// A new container written whole, never the old one cleared: Wt
		// cannot create a heading's <details> in an Ajax update, but a
		// container that is itself new writes everything inside it as HTML.
		const auto at  = indexOf(m_list);
		auto       old = removeWidget(m_list);
		m_list         = insertNew<Wt::WContainerWidget>(at);
		m_list->setId("documents-admin-list");
		old.reset();
		m_heading_order.clear();
		m_document_order.clear();
		m_rename_buttons.clear();

		const auto                                                  headings = m_deps.db.headings();
		auto                                                        docs     = m_deps.db.documents();
		std::map<long long, std::vector<documents::document_entry>> under;
		for(auto& d: docs)
		{
			under[d.heading_id].push_back(std::move(d));
		}
		// Every document in the order drawn, the headings' in turn: Move up
		// and Move down cross from one heading to the next.
		for(const auto& h: headings)
		{
			for(const auto& d: under[h.id])
			{
				m_document_order.push_back(d.id);
			}
		}

		if(headings.empty())
		{
			ui::add_paragraph(m_list, "Add a heading, then add documents under it.")->setId("documents-admin-empty");
			return;
		}
		for(const auto& h: headings)
		{
			m_heading_order.push_back(h.id);
		}
		// The headings as drawn, which a heading's drop is checked against
		// (document_headings_drag.js).
		m_list->setAttributeValue("data-headings-list", "");
		m_list->setAttributeValue("data-headings-build", list_stamp(m_heading_order));
		for(std::size_t i = 0; i < headings.size(); ++i)
		{
			add_heading_section(headings[i], under[headings[i].id], i, headings.size());
		}
	}

	void documents_admin::add_heading_section(const documents::heading_entry&               heading,
	                                          const std::vector<documents::document_entry>& docs, std::size_t index,
	                                          std::size_t count)
	{
		const auto  id      = heading.id;
		const auto  key     = std::to_string(id);
		auto* const section = m_list->addNew<Wt::WContainerWidget>();
		section->setHtmlTagName("section");
		section->setId("documents-heading-" + key);
		section->setStyleClass("documents-admin-heading");
		// A list documents_drag.js drops into.
		section->setAttributeValue("data-documents-heading", key);
		// Its list as drawn, which a drop from or into it is checked against.
		std::vector<long long> ids;
		for(const auto& d: docs)
		{
			ids.push_back(d.id);
		}
		section->setAttributeValue("data-documents-build", documents::list_stamp(ids));

		section->setAttributeValue("aria-labelledby", "documents-heading-name-" + key);
		// Lifted by its grip (document_headings_drag.js) when there is a
		// heading to pass. Not keyed on scripts: a page load's first render is
		// plain HTML upgraded later, and only the grips are rebuilt then
		// (ui::scripted_slot); without scripts there is no grip to lift by.
		section->setAttributeValue("data-drag", count > 1 ? "on" : "off");

		// The bar: the grip and the controls, drawn beside the fold's summary
		// (_documents.scss) and never inside it, where a button would toggle
		// the heading in some browsers and be flattened by a screen reader.
		auto* const bar = section->addNew<Wt::WContainerWidget>();
		bar->setStyleClass("documents-admin-heading-bar");
		// With nothing to pass, no grip: a control that does nothing.
		if(count > 1)
		{
			bar->addNew<ui::scripted_slot>(
			  [key, name = heading.title](Wt::WContainerWidget* slot) {
				  slot->setStyleClass("documents-heading-grip-slot");
				  auto* const grip = ui::add_icon_button(slot, ui::icon::grip_vertical, "Move " + name);
				  grip->setId("documents-heading-grip-" + key);
				  grip->setAttributeValue("data-headings-grip", "true");
				  grip->setAttributeValue("aria-describedby", "documents-grip-help");
			  },
			  [](Wt::WContainerWidget*) {});
		}

		auto* const actions = bar->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("documents-admin-heading-actions");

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
		auto* const stack = actions->addNew<Wt::WContainerWidget>();
		stack->setStyleClass("documents-move-stack");
		add_move_button(stack, documents::move::up, heading.title, "documents-heading-up-" + key, index == 0)
		  ->clicked()
		  .connect([this, id] { move_heading(id, documents::move::up); });
		add_move_button(stack, documents::move::down, heading.title, "documents-heading-down-" + key,
		                index + 1 == count)
		  ->clicked()
		  .connect([this, id] { move_heading(id, documents::move::down); });

		// The fold: open unless the browser last reported it folded. Its
		// summary is the heading's h2 and how many documents it holds.
		const bool  open  = !m_folded.contains(id);
		const auto  held  = docs.empty()       ? std::string{", no documents"}
		                    : docs.size() == 1 ? std::string{", 1 document"}
		                                       : ", " + std::to_string(docs.size()) + " documents";
		auto* const body  = ui::add_disclosure(section, "documents-heading-fold-" + key, "documents-heading-fold",
		                                       heading.title, open, held);
		auto* const title = ui::disclosure_summary(body);
		title->setHtmlTagName("h2");
		title->setInline(false);
		title->setId("documents-heading-name-" + key);
		body->setStyleClass("documents-heading-fold-body");
		auto* const fold = body->parent();
		// What section_drag.js's toggle listener reports, and how it was
		// drawn, so its arrival open is not reported back.
		fold->setAttributeValue("data-documents-fold", "");
		fold->setAttributeValue("data-documents-fold-open", open ? "1" : "0");

		if(docs.empty())
		{
			auto* const none = ui::add_paragraph(body, "No documents under this heading yet.", "documents-admin-none");
			none->setId("documents-heading-empty-" + key);
			// Where a drag drops into this heading (documents_drag.js).
			none->setAttributeValue("data-documents-zone", "true");
		}
		else
		{
			Wt::WContainerWidget* header_row = nullptr;
			auto* const           rows = ui::add_scrolling_table(body, "Documents under " + heading.title, &header_row);
			// The grips' column: named, but only for a screen reader.
			ui::add_header_cell(header_row, "Move")->setStyleClass("visually-hidden");
			ui::add_header_cell(header_row, "Document");
			// The highlight's column: named only for a screen reader too, so a
			// list with nothing highlighted is no wider than it was; a pill
			// in it reads beside the title.
			ui::add_header_cell(header_row, "Highlight")->setStyleClass("visually-hidden");
			for(const auto* const label: {"Type", "Who can open it", "Actions"})
			{
				ui::add_header_cell(header_row, label);
			}
			for(std::size_t i = 0; i < docs.size(); ++i)
			{
				add_document_row(rows, docs[i], index == 0 && i == 0, index + 1 == count && i + 1 == docs.size());
			}
		}

		// With JavaScript a popup, and without, /admin/documents/new/<id>.
		auto* const add_row = body->addNew<Wt::WContainerWidget>();
		add_row->setStyleClass("documents-admin-add");
		add_row->addNew<ui::scripted_slot>(
		  [this, id, key, title = heading.title](Wt::WContainerWidget* slot) {
			  auto* const add = ui::add_button(slot, "+ Add document", ui::button_kind::secondary,
			                                   "documents-add-" + key, ui::button_size::small);
			  ui::set_button_label(add, "+ Add document", "under " + title);
			  add->clicked().connect([this, id] { open_document_form(std::nullopt, id); });
		  },
		  [key, title = heading.title](Wt::WContainerWidget* slot) {
			  add_link_button(slot, "+ Add document", std::string{list_path} + "/new/" + key, "documents-add-" + key,
			                  ui::button_kind::secondary, ui::button_size::small, "+ Add document under " + title);
		  });
	}

	void documents_admin::add_document_row(Wt::WContainerWidget* rows, const documents::document_entry& d,
	                                       bool first, bool last)
	{
		const auto  id  = d.id;
		const auto  key = std::to_string(id);
		auto* const row = ui::add_row(rows);
		row->setId("documents-row-" + key);
		row->setAttributeValue("data-document-id", key);

		// The grip, in a cell of its own before the row header, so the header
		// names the row by its title alone: with scripts only, documents_drag.js
		// lifting the row by it (a pointer, or Space or Enter); without scripts
		// the cell is empty and the moves post.
		auto* const grip_cell = ui::add_data_cell(row, "documents-admin-grip");
		grip_cell->addNew<ui::scripted_slot>(
		  [key, name = d.title](Wt::WContainerWidget* slot) {
			  slot->setStyleClass("documents-grip-slot");
			  auto* const grip = ui::add_icon_button(slot, ui::icon::grip_vertical, "Move " + name);
			  grip->setId("documents-grip-" + key);
			  grip->setAttributeValue("data-documents-grip", "true");
			  grip->setAttributeValue("aria-describedby", "documents-grip-help");
		  },
		  [](Wt::WContainerWidget*) {});
		auto* const title = ui::add_row_header(row, d.title);
		title->setStyleClass("documents-admin-title");
		const bool highlighted = documents::highlighted_now(d, Wt::WDateTime::currentDateTime());
		// The state, and for the coach when it ends: a reader is never told
		// the end (the spec's non-goal), only this tab. A cell of its own,
		// never inside the row header, which names the row by its title alone
		// for every cell a screen reader reads.
		auto* const state = ui::add_data_cell(row, "documents-admin-highlight");
		if(highlighted)
		{
			auto* const pill = ui::add_text(state, "Highlighted", "state-pill state-pill-highlighted");
			pill->setId("documents-highlighted-" + key);
			ui::add_text(state, " " + highlight_end_words(d, m_deps.formats), "documents-highlight-end")
			  ->setId("documents-highlight-end-" + key);
		}
		ui::add_cell(row, type_cell(d));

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

		// The cell stays a table cell (its border and height the row's); the
		// row of buttons inside it is the flex box.
		auto* const actions_cell = ui::add_data_cell(row, "documents-admin-row-actions-cell");
		auto* const actions      = actions_cell->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("documents-admin-row-actions");
		const auto edit_name      = "Edit… " + d.title;
		const auto delete_name    = "Delete… " + d.title;
		const auto highlight_word = std::string{highlighted ? "Highlighted…" : "Highlight…"};
		actions->addNew<ui::scripted_slot>(
		  [this, id, key, title = d.title, highlight_word](Wt::WContainerWidget* slot) {
			  auto* const button = ui::add_button(slot, highlight_word, ui::button_kind::secondary,
			                                      "documents-highlight-" + key, ui::button_size::small);
			  ui::set_button_label(button, highlight_word, title);
			  button->clicked().connect([this, id] { open_highlight_form(id); });
		  },
		  [id, key, highlight_word, name = highlight_word + " " + d.title](Wt::WContainerWidget* slot) {
			  add_link_button(slot, highlight_word, document_highlight_path(id), "documents-highlight-" + key,
			                  ui::button_kind::secondary, ui::button_size::small, name);
		  });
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
		auto* const stack = actions->addNew<Wt::WContainerWidget>();
		stack->setStyleClass("documents-move-stack");
		add_move_button(stack, documents::move::up, d.title, "documents-up-" + key, first)
		  ->clicked()
		  .connect([this, id] { move_document(id, documents::move::up); });
		add_move_button(stack, documents::move::down, d.title, "documents-down-" + key, last)
		  ->clicked()
		  .connect([this, id] { move_document(id, documents::move::down); });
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
		const auto  index = static_cast<std::size_t>(found - order.begin());
		const bool  first = index == 0;
		const bool  last  = index + 1 == order.size();
		const auto  key   = std::to_string(id);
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
		m_folded.erase(id);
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
		if(const auto moved = m_deps.db.find(id); moved.has_value())
		{
			m_folded.erase(moved->heading_id);
		}
		reload();
		if(!result)
		{
			m_status.report(documents::sentence_for(result.error()));
			return;
		}
		refocus_after_move("documents-up-", "documents-down-", "documents-edit-", id, m, m_document_order);
		const auto entry = m_deps.db.find(id);
		m_status.announce("Moved " + (entry.has_value() ? entry->title : std::string{"the document"}) +
		                  (m == documents::move::up ? " up." : " down."));
	}

	void documents_admin::drop_document(const std::string& doc, const std::string& heading, int index,
	                                    const std::string& build)
	{
		if(!may_act("moved"))
		{
			return;
		}
		const auto id         = parse_id(doc);
		const auto heading_id = parse_id(heading);
		if(!id.has_value() || !heading_id.has_value() || index < 0)
		{
			// Not what documents_drag.js sends: redrawn, the outline gone, and
			// the focus on the page's heading rather than wherever Wt puts it.
			reload();
			ui::focus_heading_in_place("main-content");
			return;
		}
		// The lists the drop touches as drawn: the document's own heading's,
		// then "|" and the target's when that is another heading. A change to
		// any other heading refuses nothing.
		const auto bar      = build.find('|');
		const auto expected = bar == std::string::npos ? documents::list_stamps{.source = build, .target = build}
		                                               : documents::list_stamps{.source = build.substr(0, bar),
		                                                                        .target = build.substr(bar + 1)};
		const auto result   = m_deps.db.move_document(*id, *heading_id, index, expected);
		if(result)
		{
			m_folded.erase(*heading_id);
		}
		reload();
		if(!result)
		{
			m_status.report(documents::sentence_for(result.error()));
			return;
		}
		const auto docs  = m_deps.db.documents();
		const auto moved = std::ranges::find(docs, *id, &documents::document_entry::id);
		if(moved == docs.end())
		{
			return;
		}
		std::size_t place = 0;
		std::size_t count = 0;
		for(const auto& d: docs)
		{
			if(d.heading_id != moved->heading_id)
			{
				continue;
			}
			++count;
			if(d.id == *id)
			{
				place = count;
			}
		}
		const auto under = find_heading(m_deps.db, moved->heading_id);
		ui::focus_in_place({"documents-grip-" + std::to_string(*id)});
		m_status.announce("Moved " + moved->title + " to position " + std::to_string(place) + " of " +
		                  std::to_string(count) + " under " + (under.has_value() ? under->title : std::string{}) +
		                  ".");
	}

	void documents_admin::drop_heading(const std::string& heading, int index, const std::string& build)
	{
		if(!may_act("moved"))
		{
			return;
		}
		const auto id = parse_id(heading);
		if(!id.has_value() || index < 0)
		{
			// Not what document_headings_drag.js sends: redrawn, the outline
			// gone, and the focus on the page's heading.
			reload();
			ui::focus_heading_in_place("main-content");
			return;
		}
		// The fold is kept: a dragged heading stays as it was.
		const auto result = m_deps.db.move_heading_to(*id, index, build);
		reload();
		if(!result)
		{
			m_status.report(documents::heading_sentence_for(result.error()));
			return;
		}
		ui::focus_in_place({"documents-heading-grip-" + std::to_string(*id)});
		if(!*result)
		{
			// Dropped back where it was: nothing written, nothing said.
			return;
		}
		const auto place = std::ranges::find(m_heading_order, *id);
		const auto moved = find_heading(m_deps.db, *id);
		if(place == m_heading_order.end() || !moved.has_value())
		{
			return;
		}
		m_status.announce("Moved " + moved->title + " to position " +
		                  std::to_string(place - m_heading_order.begin() + 1) + " of " +
		                  std::to_string(m_heading_order.size()) + ".");
	}

	void documents_admin::heading_toggled(const std::string& fold_id, int open)
	{
		// Nothing is written, so nothing is re-checked: this only says how
		// the next rebuild draws the heading.
		constexpr std::string_view prefix = "documents-heading-fold-";
		if(!fold_id.starts_with(prefix))
		{
			return;
		}
		const auto id = parse_id(std::string_view{fold_id}.substr(prefix.size()));
		if(!id.has_value() || !std::ranges::contains(m_heading_order, *id))
		{
			return;
		}
		if(open != 0)
		{
			m_folded.erase(*id);
		}
		else
		{
			m_folded.insert(*id);
		}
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

		const auto                                     typed = m_heading_title.control->valueText().toUTF8();
		long long                                      saved = m_editing.value_or(0);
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
			if(result.error() != documents::document_error::heading_not_found)
			{
				// Busy: nothing changed, and the typing is still worth
				// saving, so the popup stays with it.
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
			// Redrawn first: the documents may be ones another session added
			// since this list was drawn.
			reload();
			m_status.report(documents::heading_sentence_for(documents::document_error::heading_not_empty));
			return;
		}
		auto question       = delete_heading_question(*heading);
		question.on_confirm = [this, id, title = heading->title](const std::string&) {
			// Copied out of the closure before anything is called: the
			// closure must not be read once a call could destroy it. The
			// popup runs it from a local copy, so none does today; an inline
			// box's handler destroys the running closure when its caller
			// removes the box (confirm_popup.cpp), and these copies keep this
			// safe if it is ever asked that way.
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
		if(result)
		{
			m_folded.erase(id);
		}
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
			// Copied out of the closure first, as in ask_delete_heading.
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

	void documents_admin::open_document_form(std::optional<long long> id, std::optional<long long> heading)
	{
		if(!may_act(id.has_value() ? "changed" : "added"))
		{
			return;
		}
		auto* const content = m_document_dialog->content();
		content->clear();
		// One new div, so everything below it is written as HTML.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		auto* const form   = holder->addNew<document_form>(
      m_deps,
      document_form::options{
		      .editing    = id,
		      .heading    = heading,
		      .popup      = true,
		      .summary_id = "documents-dialog-summary",
		      .saved =
          [this, editing = id.has_value(), heading](const std::string& sentence, long long saved) {
            // The heading it is now under is drawn open.
            if(const auto d = m_deps.db.find(saved); d.has_value())
            {
              m_folded.erase(d->heading_id);
            }
            reload();
            const auto* const edit = findById("documents-edit-" + std::to_string(saved));
            if(editing && edit != nullptr)
            {
              m_document_dialog->return_focus_to(*edit);
            }
            else if(const auto* const add = findById("documents-add-" + std::to_string(heading.value_or(0)));
                    add != nullptr)
            {
              m_document_dialog->return_focus_to(*add);
            }
            m_document_dialog->close();
            m_status.announce(sentence);
          },
		      .gone =
          [this](const std::string& sentence) {
            reload();
            if(m_add_heading != nullptr)
            {
              m_document_dialog->return_focus_to(*m_add_heading);
            }
            m_document_dialog->close();
            m_status.report(sentence);
          },
      });
		if(!form->ready())
		{
			const auto sentence = form->sentence();
			content->clear();
			reload();
			m_status.report(sentence);
			return;
		}
		m_document_dialog->set_title(id.has_value() ? "Edit document" : "Add a document");
		m_document_dialog->open();
		form->title_field()->setFocus();
	}

	void documents_admin::open_highlight_form(long long id)
	{
		if(!may_act("changed"))
		{
			return;
		}
		auto* const content = m_highlight_dialog->content();
		content->clear();
		// One new div, so everything below it is written as HTML.
		auto* const holder = content->addNew<Wt::WContainerWidget>();
		const auto  key    = std::to_string(id);
		auto* const form   = holder->addNew<document_highlight_form>(
      m_deps, document_highlight_form::options{
		              .document   = id,
		              .popup      = true,
		              .summary_id = "documents-highlight-dialog-summary",
		              .zone       = highlight_zone(),
		              .saved =
                  [this, key](const std::string& sentence) {
                    reload();
                    if(const auto* const button = findById("documents-highlight-" + key); button != nullptr)
                    {
                      m_highlight_dialog->return_focus_to(*button);
                    }
                    m_highlight_dialog->close();
                    m_status.announce(sentence);
                  },
		              .gone =
                  [this](const std::string& sentence) {
                    reload();
                    if(m_add_heading != nullptr)
                    {
                      m_highlight_dialog->return_focus_to(*m_add_heading);
                    }
                    m_highlight_dialog->close();
                    m_status.report(sentence);
                  },
              });
		if(!form->ready())
		{
			const auto sentence = form->sentence();
			content->clear();
			reload();
			m_status.report(sentence);
			return;
		}
		m_highlight_dialog->set_title(form->heading());
		m_highlight_dialog->open();
		if(auto* const radio = form->chosen_radio(); radio != nullptr)
		{
			radio->setFocus();
		}
	}

	void documents_admin::say_carried(const std::string& notice, const std::string& focus_id,
	                                  const std::string& note)
	{
		if(notice.empty())
		{
			return;
		}
		m_status.announce(notice, note);
		if(focus_id.empty())
		{
			return;
		}
		if(auto* const target = findById(focus_id); target != nullptr)
		{
			// The page is plain HTML here, where setFocus writes nothing:
			// autofocus is what the browser reads on load.
			target->setAttributeValue("autofocus", "autofocus");
			target->setFocus();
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
			auto        shell  = frame("Documents");
			auto* const screen = shell->body()->addNew<documents_admin>(deps_from(ctx));
			screen->say_carried(ctx.carried_notice, ctx.carried_focus, ctx.carried_note);
			return shell;
		}

		const std::string_view     rest     = std::string_view{path}.substr(list_path.size() + 1);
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
		if(rest == "new")
		{
			auto shell = frame("Add a document");
			shell->body()->addNew<document_page>(deps_from(ctx), std::nullopt);
			return shell;
		}
		constexpr std::string_view add_under = "new/";
		if(rest.starts_with(add_under))
		{
			// Only a heading that exists: anything else is the ordinary 404.
			const auto heading = parse_id(rest.substr(add_under.size()));
			const auto known   = [&] {
        const auto all = deps_from(ctx).db.headings();
        return heading.has_value() && std::ranges::any_of(all, [&](const auto& h) { return h.id == *heading; });
			};
			if(!known())
			{
				return nullptr;
			}
			auto shell = frame("Add a document");
			shell->body()->addNew<document_page>(deps_from(ctx), std::nullopt, heading);
			return shell;
		}
		if(const auto id = parse_id(rest); id.has_value())
		{
			auto shell = frame("Edit document");
			shell->body()->addNew<document_page>(deps_from(ctx), *id);
			return shell;
		}
		constexpr std::string_view highlight = "/highlight";
		if(rest.ends_with(highlight))
		{
			// Exactly /admin/documents/<id>/highlight: anything deeper fails
			// the id or the ending, and is the 404.
			const auto id = parse_id(rest.substr(0, rest.size() - highlight.size()));
			if(!id.has_value())
			{
				return nullptr;
			}
			auto shell = frame("Highlight a document");
			shell->body()->addNew<highlight_page>(deps_from(ctx), *id);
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
