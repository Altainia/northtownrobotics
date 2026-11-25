#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "admin/upload_form.hpp"
#include "media/asset.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/render_context.hpp"
#include "widgets/status_region.hpp"

namespace admin
{
	// The image picker: a popup with two tabs, "Choose an existing image" (a
	// search box and a grid of the image list) and "Add a new image" (the
	// /admin/media upload form, upload_form.hpp, and its rules). Filled into
	// a shared ui::modal_dialog, from scratch on every open, so nothing a
	// previous use left — a refusal, a half-typed key, a search — is still
	// there the next time.
	//
	// The tabs are the WAI-ARIA tab pattern: a role="tablist" of role="tab"
	// buttons, each aria-selected and aria-controls its role="tabpanel",
	// only the selected one in the Tab order, and the arrow keys, Home and End
	// moving between them (resources/js/dialog.js). Each tile is a button,
	// aria-pressed when picked, holding the picture with the image's own alt
	// text and the key as text. An entry still naming pending/ is an upload
	// that has not finished and has no public address yet, so its tile says
	// so in words instead of drawing a broken image.
	//
	// Choosing does nothing to any content: `chosen(key)` fires, and the
	// caller decides what that means. A successful upload on the Add tab
	// HAS written the image list — that is what an upload is — and then
	// fires chosen() with the new key exactly as Use would.
	enum class picker_tab
	{
		choose,
		add
	};

	// A step between Use <key> on the Choose tab and chosen(key), for a
	// caller whose choice changes more than a form field and so has to be
	// confirmed first (the dashboard's missing keys). The tabs and panels
	// give way to `host`, which the caller fills, inside the same popup.
	struct picker_review
	{
		// Empty, shown in place of the tabs. Its DOM id is "picker-review".
		Wt::WContainerWidget* host{nullptr};
		// Back to the Choose tab as it was left, the tile still picked, and
		// focus on its Use button.
		std::function<void()> back;
		// Closes the popup; chosen(key) fires inside that close.
		std::function<void()> confirm;
		// A refusal, said in the popup's own status region.
		std::function<void(const std::string& message)> report;
	};

	struct picker_options
	{
		std::string title;       // "Hero image for Unnamed Robot (2025)"
		std::string prefill_key; // Add tab's key field
		picker_tab  initial_tab{picker_tab::choose};
		bool        show_choose_tab{true};
		// When set, Use <key> opens this step instead of choosing straight
		// away. An upload on the Add tab is not reviewed: it adds an image
		// under the key typed, and changes no content.
		std::function<void(const picker_review& step, const std::string& key)> review{};
		// When set, and an upload on the Add tab had something removed that
		// a person would see is missing (an SVG's embedded picture, say),
		// this runs inside the close, just before chosen(), with
		// notes_sentence's "Removed from the SVG: …." The picker closes on a
		// successful upload, so whoever opened it is who says so.
		std::function<void(const std::string& removed)> removed{};
	};

	// Opens the picker in `dialog`. `chosen(key)` fires on Use <key> or after
	// a successful upload, inside the dialog's close, so it may call
	// modal_dialog::return_focus_to for that close. It does not fire for a
	// Close, an Escape, or a refused upload.
	void open_image_picker(ui::modal_dialog&                               dialog,
	                       const render_context&                           ctx,
	                       const picker_options&                           options,
	                       std::function<void(const std::string& key)>     chosen);

	// Adds a "Choose image…" button to `parent`, after the child of `parent`
	// that holds `field.control` (pass the container the field was added
	// to), that opens the picker titled `title` and, on chosen(), only sets
	// the field's value — marked changed as a typed edit would be — and
	// returns focus to it. Nothing is saved: the editor's own Save does that.
	//
	// Without JavaScript the button is a sentence saying to type the key
	// instead (ui::scripted_slot). Returns the button when it was built now,
	// null when it is built on the page's upgrade to Ajax or never.
	//
	// `announce` is the editor's own status announcement: an upload whose
	// SVG had something visible removed says so there, after the picker
	// closes (picker_options::removed).
	Wt::WPushButton* add_choose_image_button(Wt::WContainerWidget*                   parent,
	                                         ui::modal_dialog&                       dialog,
	                                         const render_context&                   ctx,
	                                         const form_field&                       field,
	                                         std::string                             title,
	                                         std::function<void(const std::string&)> announce);

	// The picker's content, with DOM id "image-picker". Declared here rather
	// than hidden in the .cpp for one reason: receive_upload(), which is what
	// the Add tab's file control calls once the browser has delivered the
	// file, and which a test calls directly — WFileUpload spools to a temp
	// file and cannot be driven under Wt::Test (media_editor.hpp says the
	// same of accept_upload). Everything else is private.
	class image_picker: public Wt::WContainerWidget
	{
	public:
		image_picker(ui::modal_dialog&                           dialog,
		             const render_context&                       ctx,
		             const picker_options&                       options,
		             std::function<void(const std::string& key)> chosen);

		// The Add tab's upload, given the bytes the browser delivered
		// (nullopt: no file). A refusal stays in the popup; a success closes
		// it and fires chosen() with the new key.
		void receive_upload(const std::optional<std::string>& bytes);

	private:
		struct tile
		{
			Wt::WContainerWidget* button{nullptr};
			std::string           key;
			std::string           alt_text;
		};

		void build_tabs(const picker_options& options);
		void build_choose(Wt::WContainerWidget* panel);
		void build_add(Wt::WContainerWidget* panel, const std::string& prefill_key);
		void select_tab(picker_tab tab, bool clear_status);
		void filter();
		void pick(std::size_t index);
		void use();
		void open_review(const std::string& key);
		void close_review();
		// Closes, and has chosen(key) fire inside that close.
		void finish(const std::string& key);

		ui::modal_dialog& m_dialog;
		// A COPY of the context, for media_editor_screen's m_ctx reason: the
		// handlers here fire long after the render that built the editor has
		// returned, and every member is a reference to a session-scoped
		// store or a plain value.
		render_context                              m_ctx;
		std::function<void(const std::string& key)> m_chosen;
		status_region                               m_status;

		// The caller's review step (picker_options::review), if any, and
		// where it is drawn.
		std::function<void(const picker_review&, const std::string&)> m_review_step;
		Wt::WContainerWidget* m_review{nullptr};

		Wt::WContainerWidget* m_tab_list{nullptr};
		Wt::WPushButton*      m_choose_tab{nullptr};
		Wt::WPushButton*      m_add_tab{nullptr};
		Wt::WContainerWidget* m_choose_panel{nullptr};
		Wt::WContainerWidget* m_add_panel{nullptr};

		Wt::WLineEdit*        m_search{nullptr};
		Wt::WText*            m_matches{nullptr};
		Wt::WContainerWidget* m_use_row{nullptr};
		Wt::WPushButton*      m_use{nullptr};
		std::vector<tile>     m_tiles;
		std::optional<std::size_t> m_picked;
		// Set by finish(): what chosen() is given when the close it starts runs.
		std::optional<std::string> m_finished_key;
		// notes_sentence of the upload that finished, "" for a Use.
		std::string                                     m_finished_removed;
		std::function<void(const std::string& removed)> m_removed;

		upload_form m_upload;
	};
} // namespace admin
