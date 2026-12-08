#pragma once

#include <Wt/WContainerWidget.h>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "documents/document.hpp"
#include "documents/document_db.hpp"
#include "widgets/form_field.hpp"
#include "widgets/status_region.hpp"

struct render_context; // widgets/render_context.hpp

namespace Wt
{
	class WPushButton;
} // namespace Wt

namespace ui
{
	class confirm_popup;
	class modal_dialog;
} // namespace ui

namespace admin
{
	// What the Documents tab and its pages hold: the long-lived stores and the
	// live session, never the render_context (a stack local).
	struct documents_admin_deps
	{
		documents::document_db& db;
		std::filesystem::path   media_dir;
		auth::user_db&          users;
		// By reference: refresh_actor writes the re-read through it before a
		// press is honoured.
		auth::session_data&     session;
		std::function<void()>   on_signed_out;
	};

	// /admin/documents (spec 2026-12-07-team-documents-design.md, "The Site
	// admin tab"), administer_site's alone: a section per heading
	// (#documents-heading-<id>: its h2, Move up, Move down, Rename…, Delete…,
	// ids documents-heading-up-/-down-/-rename-/-delete-<id>), each with a
	// captioned table of its documents (#documents-row-<id>: title, type and
	// size, the roles as labels, Move up, Move down, Edit…, Delete…, ids
	// documents-up-/-down-/-edit-/-delete-<id>), then "+ Add heading"
	// (#documents-add-heading) and "+ Add document" (#documents-add).
	//
	// Add and Rename heading are the popup #documents-heading-dialog (field
	// #documents-heading-title), or /admin/documents/headings/new and
	// /admin/documents/headings/<id> without JavaScript; a delete is asked in
	// #documents-confirm, or on /admin/documents/<id>/delete and
	// /admin/documents/headings/<id>/delete. Every press re-reads the actor
	// (admin::refresh_actor), returns at once on a sign-out, refuses without
	// administer_site, and says a document_error's sentence in the status
	// region, then reloads.
	class documents_admin: public Wt::WContainerWidget
	{
	public:
		explicit documents_admin(documents_admin_deps deps);

		// Reads the headings and documents again and redraws the list.
		void reload();

	private:
		// The press's re-check. False when the caller must return at once:
		// signed out (nothing more is done here), or no longer holding
		// administer_site (the list reloaded and the refusal reported).
		bool may_act(const std::string& what_did_not_happen);

		void move_heading(long long id, documents::move m);
		void move_document(long long id, documents::move m);
		void open_heading_form(std::optional<long long> id);
		void save_heading();
		void ask_delete_heading(long long id);
		void delete_heading(long long id, const std::string& title);
		void ask_delete_document(long long id);
		void delete_document(long long id, const std::string& title);

		// The add and edit form for a document, which the next task builds:
		// `id` is the document being edited, none for a new one.
		void open_document_form(std::optional<long long> id);

		void add_heading_section(const documents::heading_entry&                 heading,
		                         const std::vector<documents::document_entry>& docs,
		                         std::size_t index, std::size_t count);
		void add_document_row(Wt::WContainerWidget* rows, const documents::document_entry& d, std::size_t index,
		                      std::size_t count);
		// After a move: focus the same button, or at an end the other one, or
		// with nothing to move past the row's next control.
		void refocus_after_move(const std::string& prefix_up, const std::string& prefix_down,
		                        const std::string& fallback, long long id, documents::move m,
		                        const std::vector<long long>& order);

		documents_admin_deps m_deps;
		status_region        m_status;
		Wt::WContainerWidget* m_list{nullptr};
		Wt::WWidget*          m_add_heading{nullptr};

		// The order reload() drew, for refocusing after a move.
		std::vector<long long>                        m_heading_order;
		std::map<long long, std::vector<long long>>   m_document_order;
		std::map<long long, long long>                m_heading_of;
		// Rename… buttons by heading id, for the popup's return focus.
		std::map<long long, Wt::WWidget*>             m_rename_buttons;

		// Built once in the constructor: a <dialog> cannot be made in an Ajax
		// update. Refilled for each use.
		ui::modal_dialog*  m_dialog{nullptr};
		ui::confirm_popup* m_confirm{nullptr};
		status_region      m_dialog_status;
		form_field         m_heading_title;
		// The heading the popup renames, none when it adds.
		std::optional<long long> m_editing;
	};

	// /admin/documents and the paths under it, each in the admin frame with
	// the Documents tab current: the list, /headings/new, /headings/<id>,
	// /headings/<id>/delete and /<id>/delete. nullptr for anything else, and
	// with no document store (the site's 404). Callers must already have
	// checked administer_site.
	std::unique_ptr<Wt::WWidget> make_documents_screen(const std::string& path, const render_context& ctx);
} // namespace admin
