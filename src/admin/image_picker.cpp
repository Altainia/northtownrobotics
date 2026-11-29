#include "image_picker.hpp"

#include <Wt/WImage.h>
#include <Wt/WLink.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "admin/media_worklist.hpp"
#include "admin/revocation.hpp"
#include "media/media_store.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		constexpr const char* choose_tab_id   = "picker-tab-choose";
		constexpr const char* add_tab_id      = "picker-tab-add";
		constexpr const char* choose_panel_id = "picker-panel-choose";
		constexpr const char* add_panel_id    = "picker-panel-add";

		Wt::WPushButton* add_tab(Wt::WContainerWidget* list, const char* id, const char* panel_id,
		                         const std::string& label)
		{
			auto* const tab = list->addNew<Wt::WPushButton>();
			tab->setId(id);
			tab->setStyleClass("picker-tab");
			tab->setAttributeValue("type", "button");
			tab->setAttributeValue("role", "tab");
			tab->setAttributeValue("aria-controls", panel_id);
			ui::set_plain_text(tab, label);
			return tab;
		}

		Wt::WContainerWidget* add_panel(Wt::WContainerWidget* parent, const char* id, const char* tab_id,
		                                bool in_tablist)
		{
			auto* const panel = parent->addNew<Wt::WContainerWidget>();
			panel->setId(id);
			panel->setStyleClass("picker-panel");
			if(in_tablist)
			{
				panel->setAttributeValue("role", "tabpanel");
				panel->setAttributeValue("aria-labelledby", tab_id);
			}
			return panel;
		}

		bool contains_folded(const std::string& haystack, const std::string& folded_needle)
		{
			return text::to_lower(haystack).find(folded_needle) != std::string::npos;
		}

		bool key_is_listed(const media::manifest_document& doc, const std::string& key)
		{
			return std::ranges::any_of(doc.assets, [&key](const asset_entry& a) { return a.key == key; });
		}

		// The key a caller's prefill names, when the image list has no image
		// under it: the one key worth offering for a new image, because a
		// listed one is refused. "" when it is listed, blank, or the image
		// list cannot be read.
		std::string free_key(const render_context& ctx, const std::string& prefill)
		{
			const auto trimmed = text::trim_copy(prefill);
			if(trimmed.empty())
			{
				return {};
			}
			const auto loaded = ctx.manifest.load();
			if(loaded.parse_failed || key_is_listed(loaded.document, trimmed))
			{
				return {};
			}
			return trimmed;
		}

		Wt::WPushButton* add_step_button(Wt::WContainerWidget* parent, const char* id, const std::string& label,
		                                 bool primary)
		{
			auto* const button = parent->addNew<Wt::WPushButton>();
			button->setId(id);
			button->setStyleClass(primary ? "button button-primary" : "button");
			button->setAttributeValue("type", "button");
			ui::set_plain_text(button, label);
			return button;
		}
	} // namespace

	image_picker::image_picker(ui::modal_dialog&                           dialog,
	                           const render_context&                       ctx,
	                           const picker_options&                       options,
	                           std::function<void(const std::string& key)> chosen):
	  m_dialog{dialog}, m_ctx{ctx}, m_chosen{std::move(chosen)}, m_review_step{options.review},
	  m_finish_step{options.finish_step}, m_on_adopted{options.on_adopted}, m_prefill_key{options.prefill_key},
	  m_removed{options.removed}
	{
		setId("image-picker");
		setStyleClass("image-picker");
		// First, so a refusal is read before anything else. No live region:
		// a success closes the popup, and whoever opened it says what
		// happened.
		m_status.attach(this, "picker-summary", false);
		build_tabs(options);

		// chosen() fires inside the close, so the caller can still name a
		// focus target for it. This widget lives until the next open clears
		// the dialog's content, which is after this close has run.
		m_dialog.on_next_close(
		  [this]
		  {
			  if(!m_finished_key.has_value())
			  {
				  return;
			  }
			  if(!m_finished_removed.empty() && m_removed)
			  {
				  m_removed(m_finished_removed);
			  }
			  if(m_finished_adopted && m_on_adopted)
			  {
				  m_on_adopted(*m_finished_key);
			  }
			  else if(m_chosen)
			  {
				  m_chosen(*m_finished_key);
			  }
		  });
	}

	void image_picker::build_tabs(const picker_options& options)
	{
		// The Add tab's key: a listed key would only be refused there.
		const auto add_key = free_key(m_ctx, options.prefill_key);
		if(!options.show_choose_tab)
		{
			// One way in, so no tabs: a tablist of one tab is a control
			// that does nothing.
			m_add_panel = add_panel(this, add_panel_id, nullptr, false);
			build_add(m_add_panel, add_key);
		}
		else
		{
			build_tablist(options, add_key);
		}

		if(m_review_step || m_finish_step)
		{
			m_review = addNew<Wt::WContainerWidget>();
			m_review->setId("picker-review");
			m_review->setStyleClass("picker-review");
			m_review->hide();
		}
	}

	void image_picker::build_tablist(const picker_options& options, const std::string& add_key)
	{
		auto* const list = addNew<Wt::WContainerWidget>();
		m_tab_list       = list;
		list->setStyleClass("picker-tabs");
		list->setAttributeValue("role", "tablist");
		list->setAttributeValue("aria-label", "Where the image comes from");
		m_choose_tab = add_tab(list, choose_tab_id, choose_panel_id, "Choose an existing image");
		m_add_tab    = add_tab(list, add_tab_id, add_panel_id, "Add a new image");
		m_choose_tab->clicked().connect(this, [this] { select_tab(picker_tab::choose, true); });
		m_add_tab->clicked().connect(this, [this] { select_tab(picker_tab::add, true); });

		m_choose_panel = add_panel(this, choose_panel_id, choose_tab_id, true);
		m_add_panel    = add_panel(this, add_panel_id, add_tab_id, true);
		build_choose(m_choose_panel);
		build_add(m_add_panel, add_key);
		select_tab(options.initial_tab, false);

		// The adopt form, in place of the tabs and panels while it is open.
		m_adopt = addNew<Wt::WContainerWidget>();
		m_adopt->setId("picker-adopt");
		m_adopt->setStyleClass("picker-adopt");
		m_adopt->hide();
	}

	void image_picker::select_tab(picker_tab tab, bool clear_status)
	{
		if(m_choose_tab == nullptr)
		{
			return;
		}
		const bool choose = tab == picker_tab::choose;
		// Only the selected tab is a Tab stop; the arrow keys reach the other
		// (dialog.js).
		m_choose_tab->setAttributeValue("aria-selected", choose ? "true" : "false");
		m_choose_tab->setAttributeValue("tabindex", choose ? "0" : "-1");
		m_add_tab->setAttributeValue("aria-selected", choose ? "false" : "true");
		m_add_tab->setAttributeValue("tabindex", choose ? "-1" : "0");
		m_choose_panel->setHidden(!choose);
		m_add_panel->setHidden(choose);
		if(clear_status)
		{
			// A refusal belongs to the panel it happened on.
			m_status.clear();
		}
	}

	void image_picker::build_choose(Wt::WContainerWidget* const panel)
	{
		// Built again after an upload or adopt (close_review), so nothing
		// may point into the panel's previous contents.
		m_tiles.clear();
		m_picked.reset();
		m_unlisted.clear();
		m_adopting.reset();
		m_search  = nullptr;
		m_matches = nullptr;
		m_use_row = nullptr;
		m_use     = nullptr;

		const auto loaded = m_ctx.manifest.load();
		if(loaded.parse_failed)
		{
			ui::add_paragraph(panel,
			                  "The image list (media/manifest.json) could not be read, so there is nothing to "
			                  "choose from. Open Media to see what is wrong with it.")
			  ->setId("picker-unreadable");
			return;
		}

		auto assets = loaded.document.assets;
		if(assets.empty())
		{
			ui::add_paragraph(panel, "The image list is empty, so there is nothing to choose yet. Add one on the "
			                         "\"Add a new image\" tab.")
			  ->setId("picker-empty");
			build_unlisted(panel, loaded.document);
			return;
		}
		// By key, so a coach who knows roughly what it is called can find it
		// by eye as well as by searching.
		std::ranges::sort(assets, {}, &asset_entry::key);

		auto search = add_form_field(panel, "picker-search", "Search by key or alt text",
		                             std::make_unique<Wt::WLineEdit>(), false);
		m_search    = static_cast<Wt::WLineEdit*>(search.control);
		m_search->setAttributeValue("type", "search");
		m_search->setAttributeValue("autocomplete", "off");
		// A filter, not work: closing the popup after a search loses
		// nothing, so typing here never makes dialog.js ask first.
		m_search->setAttributeValue("data-dialog-ignore", "");
		m_search->textInput().connect(this, [this] { filter(); });

		// Says how many tiles a search left, or that it left none. Polite,
		// so a screen reader hears it after the keystroke, not instead of it.
		m_matches = ui::add_paragraph(panel, "", "picker-matches");
		m_matches->setId("picker-matches");
		m_matches->setAttributeValue("role", "status");
		m_matches->setAttributeValue("aria-live", "polite");

		auto* const grid = panel->addNew<Wt::WContainerWidget>();
		grid->setHtmlTagName("ul");
		grid->setStyleClass("picker-grid");
		grid->setAttributeValue("aria-label", "Images");

		for(std::size_t i = 0; i < assets.size(); ++i)
		{
			const auto& asset = assets[i];
			auto* const item  = grid->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			auto* const button = item->addNew<Wt::WContainerWidget>();
			button->setHtmlTagName("button");
			button->setId("picker-tile-" + std::to_string(i));
			button->setStyleClass("picker-tile");
			button->setAttributeValue("type", "button");
			button->setAttributeValue("aria-pressed", "false");

			if(media::is_pending_path(asset.path))
			{
				// An entry still naming pending/ has no public address until
				// its upload is finished, so a picture here would be a broken
				// image. Words in its place, the same footprint.
				ui::add_text(button, "Not finished uploading, so no picture yet", "picker-thumb picker-no-picture");
			}
			else
			{
				// The image's own alt text: this is the one place the picture
				// is the thing being chosen, so it is what a screen reader
				// should hear.
				auto* const picture = button->addNew<Wt::WImage>(
				  Wt::WLink{Wt::LinkType::Url, std::string{paths::media_prefix} + asset.path},
				  Wt::WString::fromUTF8(asset.alt_text));
				picture->setStyleClass("picker-thumb");
				picture->setAttributeValue("loading", "lazy");
			}
			ui::add_text(button, asset.key, "picker-tile-key");

			button->clicked().connect(this, [this, i] { pick(i); });
			m_tiles.push_back(tile{button, asset.key, asset.alt_text});
		}

		// Below the grid in the markup and held in view by CSS (_picker.scss),
		// so it is reached after the tiles and never scrolled out of sight.
		m_use_row = panel->addNew<Wt::WContainerWidget>();
		m_use_row->setStyleClass("picker-use-row");
		m_use = m_use_row->addNew<Wt::WPushButton>();
		m_use->setId("picker-use");
		m_use->setStyleClass("button button-primary");
		m_use->setAttributeValue("type", "button");
		m_use->clicked().connect(this, [this] { use(); });
		m_use_row->hide();

		build_unlisted(panel, loaded.document);
	}

	void image_picker::build_unlisted(Wt::WContainerWidget* const panel, const media::manifest_document& doc)
	{
		// The gate every content edit has. Every route to a picker already
		// needs administer_site, so this hides nothing from anyone who could
		// otherwise reach it; the adopt re-checks the actor itself.
		if(!may_edit_content(m_ctx.session))
		{
			return;
		}
		std::vector<media::unlisted_file> files;
		for(auto& file: media::find_unlisted_files(doc, m_ctx.media_dir))
		{
			// Only what sniffs as an image: the preview sends nothing else,
			// and nothing else could be adopted.
			if(file.is_image)
			{
				files.push_back(std::move(file));
			}
		}
		if(files.empty())
		{
			return;
		}

		auto* const group = panel->addNew<Wt::WContainerWidget>();
		group->setId("picker-unlisted");
		group->setStyleClass("picker-unlisted");
		group->setAttributeValue("role", "group");
		group->setAttributeValue("aria-labelledby", "picker-unlisted-heading");
		ui::add_heading(group, "h3", "Files not in the image list yet", "picker-unlisted-heading")
		  ->setId("picker-unlisted-heading");
		ui::add_paragraph(group,
		                  "On the server, but not in the image list, so nothing can show them yet. Picking one adds "
		                  "it to the image list and then chooses it. If what you are editing is then never saved, "
		                  "the image stays in the image list unused, and the dashboard shows it on its Unused "
		                  "images list.")
		  ->setId("picker-unlisted-help");

		auto* const grid = group->addNew<Wt::WContainerWidget>();
		grid->setHtmlTagName("ul");
		grid->setStyleClass("picker-grid");
		grid->setAttributeValue("aria-label", "Files not in the image list yet");

		for(std::size_t i = 0; i < files.size(); ++i)
		{
			const auto& file = files[i];
			auto* const item = grid->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");

			auto* const button = item->addNew<Wt::WContainerWidget>();
			button->setHtmlTagName("button");
			button->setId("picker-unlisted-" + std::to_string(i));
			button->setStyleClass("picker-tile");
			button->setAttributeValue("type", "button");
			button->setAttributeValue("aria-pressed", "false");
			// Empty alt: the file has no alt text yet, and its name is the
			// tile's text right beneath, so a screen reader hears it once.
			auto* const picture =
			  button->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, unlisted_preview_url(file.relative_path)}, "");
			picture->setStyleClass("picker-thumb");
			picture->setAttributeValue("loading", "lazy");
			ui::add_text(button, file.relative_path, "picker-tile-key");

			button->clicked().connect(this, [this, i] { open_adopt(i); });
			m_unlisted.push_back(unlisted_tile{button, file.relative_path});
		}
	}

	void image_picker::build_add(Wt::WContainerWidget* const panel, const std::string& prefill_key)
	{
		add_upload_rules(panel);
		ui::add_paragraph(panel,
		                  "Uploading adds the image to the image list straight away, and then chooses it as "
		                  "though you had picked it.");
		m_upload = add_upload_form(
		  panel, "picker-upload", [this](const upload_form& form) { receive_upload(received_bytes(*form.file)); },
		  [this](const std::string& message) { m_status.report(message); });
		m_upload.key.control->setValueText(Wt::WString::fromUTF8(prefill_key));
	}

	void image_picker::filter()
	{
		const auto query  = text::trim_copy(m_search->valueText().toUTF8());
		const auto folded = text::to_lower(query);

		std::size_t shown = 0;
		for(const auto& tile: m_tiles)
		{
			const bool match =
			  folded.empty() || contains_folded(tile.key, folded) || contains_folded(tile.alt_text, folded);
			// The <li>, so a hidden tile leaves no empty list item behind.
			tile.button->parent()->setHidden(!match);
			shown += match ? 1 : 0;
		}

		if(folded.empty())
		{
			ui::set_plain_text(m_matches, "");
		}
		else if(shown == 0)
		{
			ui::set_plain_text(m_matches, "No image's key or alt text contains \"" + query + "\".");
		}
		else
		{
			ui::set_plain_text(m_matches, std::to_string(shown) + " of " + std::to_string(m_tiles.size()) +
			                                (m_tiles.size() == 1 ? " image matches." : " images match."));
		}
	}

	void image_picker::pick(std::size_t index)
	{
		if(m_picked.has_value())
		{
			m_tiles[*m_picked].button->setAttributeValue("aria-pressed", "false");
		}
		m_picked = index;
		m_tiles[index].button->setAttributeValue("aria-pressed", "true");
		ui::set_plain_text(m_use, "Use " + m_tiles[index].key);
		m_use_row->show();
	}

	void image_picker::use()
	{
		if(!m_picked.has_value())
		{
			return;
		}
		if(m_review_step)
		{
			open_review(m_tiles[*m_picked].key);
			return;
		}
		complete(m_tiles[*m_picked].key, route::use);
	}

	void image_picker::hide_tabs()
	{
		m_status.clear();
		for(auto* const part: {static_cast<Wt::WWidget*>(m_tab_list), static_cast<Wt::WWidget*>(m_choose_panel),
		                       static_cast<Wt::WWidget*>(m_add_panel), static_cast<Wt::WWidget*>(m_adopt)})
		{
			if(part != nullptr)
			{
				part->hide();
			}
		}
	}

	void image_picker::restore_tabs(picker_tab tab)
	{
		m_status.clear();
		if(m_tab_list == nullptr)
		{
			m_add_panel->show();
			return;
		}
		m_tab_list->show();
		select_tab(tab, true);
	}

	void image_picker::open_review(const std::string& key)
	{
		hide_tabs();
		// Cleared here, from the Use button outside it, never from inside a
		// step: a step's own buttons may be what is running.
		m_review->clear();
		m_review->show();
		auto* const host = m_review->addNew<Wt::WContainerWidget>();
		// The step's handlers are this widget's: the step lives inside it,
		// and goes with it when the next open clears the dialog.
		m_review_step(picker_review{.host    = host,
		                            .back    = [this] { close_review(route::use); },
		                            .confirm = [this, key] { complete(key, route::use, true); },
		                            .report  = [this](const std::string& message) { m_status.report(message); }},
		              key);
	}

	void image_picker::open_finish_step(const std::string& key, route how, bool inside_step)
	{
		hide_tabs();
		if(how != route::use)
		{
			// What was typed has been used: the image is in the list now,
			// so closing from here loses nothing and need not ask.
			m_dialog.mark_clean();
		}
		if(inside_step)
		{
			// After a review step, whose Confirm is what is running: hidden,
			// not deleted, beside this one. open_review cleared any earlier
			// step, so it is the only one.
			for(auto* const child: m_review->children())
			{
				child->hide();
			}
		}
		else
		{
			// From Use, an upload or an adopt, none of them inside the host:
			// a step left by an earlier Back goes, so its ids are not repeated.
			m_review->clear();
		}
		m_review->show();
		auto* const host = m_review->addNew<Wt::WContainerWidget>();
		m_finish_step(picker_review{.host       = host,
		                            .back       = [this, how] { close_review(how); },
		                            .confirm    = [this, key] { finish(key); },
		                            .report     = [this](const std::string& message) { m_status.report(message); },
		                            .key_is_new = how != route::use,
		                            .removed    = m_finished_removed},
		              key);
	}

	void image_picker::close_review(route how)
	{
		// Hidden, not cleared: this runs inside the step's own Back button's
		// click, and the step is redrawn from scratch on the next Use.
		m_review->hide();
		if(m_list_changed && m_choose_panel != nullptr)
		{
			// An upload or adopt went in since the grid was drawn: the new
			// image belongs in it, and an adopted file is no longer unlisted.
			m_choose_panel->clear();
			build_choose(m_choose_panel);
			m_list_changed = false;
		}
		const auto tab = how == route::upload ? picker_tab::add : picker_tab::choose;
		restore_tabs(tab);
		// Where the person was: the button that opened the step, when it is
		// still there, else the tab they come back to.
		if(how == route::use && m_use != nullptr && m_picked.has_value())
		{
			m_use->setFocus();
		}
		else if(m_tab_list != nullptr)
		{
			(tab == picker_tab::add ? m_add_tab : m_choose_tab)->setFocus();
		}
	}

	void image_picker::open_adopt(std::size_t index)
	{
		if(m_adopting.has_value())
		{
			m_unlisted[*m_adopting].button->setAttributeValue("aria-pressed", "false");
		}
		m_adopting = index;
		const auto& file = m_unlisted[index];
		file.button->setAttributeValue("aria-pressed", "true");

		hide_tabs();
		// Cleared from the tile's click, outside the form.
		m_chooser.reset();
		m_adopt->clear();
		m_adopt->show();

		ui::add_heading(m_adopt, "h3", "Add " + file.relative_path + " to the image list", "picker-adopt-heading")
		  ->setId("picker-adopt-heading");
		// Empty alt: the heading above names the file.
		auto* const picture =
		  m_adopt->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, unlisted_preview_url(file.relative_path)}, "");
		picture->setStyleClass("review-picture");

		auto* const form = m_adopt->addNew<Wt::WContainerWidget>();
		form->setStyleClass("admin-form");
		ui::add_paragraph(form, "Its camera details (location, date, camera serial number) are removed and the file "
		                        "is rewritten without them, exactly as an upload's are. Then it is chosen here.");

		// The field's own key when that key has no image yet — this file
		// may be what it is waiting for. Otherwise a key from the file's
		// name, as "Another key…": never a key that is taken.
		auto prefill = free_key(m_ctx, m_prefill_key);
		if(prefill.empty())
		{
			const auto slash = file.relative_path.rfind('/');
			const auto name  = file.relative_path.substr(slash == std::string::npos ? 0 : slash + 1);
			prefill          = text::slugify(std::filesystem::path{name}.stem().string());
		}
		m_chooser      = std::make_unique<key_chooser>(form, "picker-adopt", current_missing_images(m_ctx), prefill);
		m_adopt_alt    = add_form_field(form, "picker-adopt-alt", "Alt text", std::make_unique<Wt::WLineEdit>(), true);
		m_adopt_credit =
		  add_form_field(form, "picker-adopt-credit", "Credit", std::make_unique<Wt::WLineEdit>(), false);

		auto* const row    = form->addNew<Wt::WContainerWidget>();
		row->setStyleClass("review-actions");
		auto* const submit = add_step_button(row, "picker-adopt-submit", "Add and use", true);
		auto* const back   = add_step_button(row, "picker-adopt-back", "Back", false);
		submit->clicked().connect(this, [this] { submit_adopt(); });
		back->clicked().connect(this, [this] { close_adopt(); });
		m_chooser->focus_target()->setFocus();
	}

	void image_picker::close_adopt()
	{
		// Hidden, not cleared: this is the form's own Back button's click.
		m_adopt->hide();
		restore_tabs(picker_tab::choose);
		// The tile the form was for, still pressed.
		if(m_adopting.has_value())
		{
			m_unlisted[*m_adopting].button->setFocus();
		}
	}

	void image_picker::submit_adopt()
	{
		if(!m_adopting.has_value() || m_chooser == nullptr)
		{
			return;
		}
		if(const auto refusal = check_adopt_fields(*m_chooser, m_adopt_alt); !refusal.empty())
		{
			m_status.report(refusal);
			return;
		}
		// The actor as the database has it now, not as the popup found it:
		// a session demoted or removed since is refused, not half served.
		if(const auto refusal = content_delete_refusal(m_ctx.users, m_ctx.session, m_ctx.on_signed_out, "added");
		   !refusal.empty())
		{
			m_status.report(refusal);
			return;
		}
		const auto key = m_chooser->key();
		std::vector<std::string> notes;
		const auto error =
		  adopt_unlisted_file(m_ctx, m_unlisted[*m_adopting].relative_path, key,
		                      trim(m_adopt_alt.control->valueText().toUTF8()),
		                      trim(m_adopt_credit.control->valueText().toUTF8()), &notes);
		if(!error.empty())
		{
			// A taken key, a file that has gone, a manifest conflict: said
			// here, and the form stays as it was typed.
			m_status.report(error);
			return;
		}
		m_list_changed     = true;
		m_finished_removed = notes_sentence(notes);
		complete(key, route::adopt);
	}

	void image_picker::complete(const std::string& key, route how, bool inside_step)
	{
		m_finished_adopted = how == route::adopt;
		if(how == route::use)
		{
			// Nothing was written, so nothing was removed: notes left by an
			// upload or adopt before a Back belong to that image, not this one.
			m_finished_removed.clear();
		}
		if(m_finish_step)
		{
			open_finish_step(key, how, inside_step);
			return;
		}
		finish(key);
	}

	void image_picker::receive_upload(const std::optional<std::string>& bytes)
	{
		// The sign-in first, as every admin write: signed out, the tab is
		// already on /members and nothing below may run.
		if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		// Still signed in is not still permitted: a demotion since the render
		// leaves the account present and the write refused.
		if(const auto refusal = content_write_refusal(m_ctx.session, "added"); !refusal.empty())
		{
			m_status.report(refusal);
			return;
		}
		// Add adds: a key already in the image list is refused, never
		// replaced, because that image may be another robot's or sponsor's.
		std::vector<std::string> notes;
		const auto error = submit_upload(m_ctx, m_upload, bytes, existing_key::refuse, &notes);
		if(!error.empty())
		{
			m_status.report(error);
			return;
		}
		m_list_changed     = true;
		m_finished_removed = notes_sentence(notes);
		complete(trim(m_upload.key.control->valueText().toUTF8()), route::upload);
	}

	void image_picker::finish(const std::string& key)
	{
		m_finished_key = key;
		m_dialog.close();
	}

	void open_image_picker(ui::modal_dialog&                           dialog,
	                       const render_context&                       ctx,
	                       const picker_options&                       options,
	                       std::function<void(const std::string& key)> chosen)
	{
		// The picker is built from the image list on the server: the sign-in
		// first, and nothing after a sign-out (the tab is already on /members).
		if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) == actor_state::signed_out)
		{
			return;
		}
		dialog.set_title(options.title);
		// From scratch, every time: nothing a previous use left — a refusal,
		// a half-typed key, a search — survives into this one.
		dialog.content()->clear();
		dialog.content()->addNew<image_picker>(dialog, ctx, options, std::move(chosen));
		dialog.open();
	}

	static void fill_key_preview(Wt::WContainerWidget* const preview, const render_context& ctx, const std::string& raw_key)
	{
		preview->clear();
		const std::string key{text::trim(raw_key)};
		if(key.empty())
		{
			return;
		}
		// The manifest, not media_db: it is what the picker's own tiles read,
		// and it is current the instant an upload on the Add tab has written
		// it, where media_db's tables lag whenever a rescan was incomplete.
		const auto loaded = ctx.manifest.load();
		const auto found  = std::ranges::find(loaded.document.assets, key, &asset_entry::key);
		if(found == loaded.document.assets.end())
		{
			ui::add_paragraph(preview, "No image has this key yet.", "field-help");
			return;
		}
		if(media::is_pending_path(found->path))
		{
			ui::add_paragraph(preview, "This image's upload hasn't finished yet.", "field-help");
			return;
		}
		auto* const thumb = preview->addNew<Wt::WImage>(
		  Wt::WLink{Wt::LinkType::Url, std::string{paths::media_prefix} + found->path},
		  Wt::WString::fromUTF8(found->alt_text));
		thumb->setStyleClass("worklist-thumb");
		thumb->setAttributeValue("width", "44");
		thumb->setAttributeValue("height", "44");
		// The picture already carries the alt text for a screen reader; the
		// visible caption is for everyone else, so it is not read twice.
		ui::add_text(preview, found->alt_text, "key-preview-caption field-help")
		  ->setAttributeValue("aria-hidden", "true");
	}

	Wt::WPushButton* add_choose_image_button(Wt::WContainerWidget* const             parent,
	                                         ui::modal_dialog&                       dialog,
	                                         const render_context&                   ctx,
	                                         const form_field&                       field,
	                                         std::string                             title,
	                                         std::function<void(const std::string&)> announce)
	{
		auto* const control = field.control;

		// After whichever child of `parent` holds the control: the field's
		// own group when `parent` is the form it was added to.
		Wt::WWidget* holder = control;
		while(holder != nullptr && holder->parent() != parent)
		{
			holder = holder->parent();
		}
		const int at = holder != nullptr ? parent->indexOf(holder) + 1 : parent->count();

		// Server-rendered, so it works without JavaScript and is built outside
		// the scripted slot. Always present (an empty live region is what
		// screen readers need in order to announce a later change).
		auto  preview_owner = std::make_unique<Wt::WContainerWidget>();
		auto* const preview = preview_owner.get();
		preview->setId(control->id() + "-preview");
		preview->setStyleClass("key-preview");
		preview->setAttributeValue("role", "status");
		preview->setAttributeValue("aria-live", "polite");
		preview->setAttributeValue("aria-atomic", "true");
		fill_key_preview(preview, ctx, control->valueText().toUTF8());
		// A key typed, then left; and a pick, which emits changed() itself
		// (even for the key already in the field).
		// The preview reads the image list on the server: the sign-in first,
		// and nothing after a sign-out.
		control->changed().connect(preview,
		                           [preview, ctx, control]
		                           {
			                           if(refresh_actor(ctx.users, ctx.session, ctx.on_signed_out) ==
			                              actor_state::signed_out)
			                           {
				                           return;
			                           }
			                           fill_key_preview(preview, ctx, control->valueText().toUTF8());
		                           });

		auto slot = std::make_unique<ui::scripted_slot>(
		  [&dialog, ctx, control, title, announce](Wt::WContainerWidget* const host)
		  {
			  auto* const button = host->addNew<Wt::WPushButton>();
			  button->setId(control->id() + "-choose");
			  button->setStyleClass("button picker-open");
			  button->setAttributeValue("type", "button");
			  button->setAttributeValue("aria-haspopup", "dialog");
			  ui::set_plain_text(button, "Choose image…");
			  // The visible words first (WCAG 2.5.3), then which field, so
			  // the four on a page of sections are told apart.
			  button->setAttributeValue("aria-label", "Choose image: " + title);
			  button->clicked().connect(
			    [&dialog, ctx, control, title, announce]
			    {
				    // What an upload's or adopt's cleaner removed: set inside the
				    // close just before chosen(), which says it with the key.
				    auto removed = std::make_shared<std::string>();
				    open_image_picker(dialog, ctx,
				                      {.title       = title,
				                       .prefill_key = control->valueText().toUTF8(),
				                       .removed = [removed](const std::string& sentence) { *removed = sentence; }},
				                      [&dialog, control, announce, removed](const std::string& key)
				                      {
					                      // Either route put the image in the list, so one
					                      // wording fits both an upload and an adopt.
					                      if(!removed->empty() && announce)
					                      {
						                      announce("Added " + key + " to the image list. " + *removed);
					                      }
					                      // Only the field. The editor's own Save is what
					                      // stores it, so every other unsaved edit in the
					                      // form is exactly as it was.
					                      control->setValueText(Wt::WString::fromUTF8(key));
					                      control->changed().emit();
					                      dialog.return_focus_to(*control);
				                      });
			    });
		  },
		  [](Wt::WContainerWidget* const host)
		  {
			  ui::add_paragraph(host,
			                    "Choosing an image needs JavaScript, which is off in this browser. Type the image's "
			                    "key into the field instead; every key is listed on the Media screen.",
			                    "script-needed field-help");
		  });
		auto* const placed = parent->insertWidget(at, std::move(slot));
		placed->setStyleClass("picker-open-slot");
		parent->insertWidget(at + 1, std::move(preview_owner));
		return placed->count() > 0 ? dynamic_cast<Wt::WPushButton*>(placed->widget(0)) : nullptr;
	}
} // namespace admin
