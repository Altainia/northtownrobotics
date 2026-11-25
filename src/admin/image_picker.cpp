#include "image_picker.hpp"

#include <Wt/WImage.h>
#include <Wt/WLink.h>

#include <algorithm>
#include <memory>
#include <utility>

#include "admin/editor_widgets.hpp"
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
	} // namespace

	image_picker::image_picker(ui::modal_dialog&                           dialog,
	                           const render_context&                       ctx,
	                           const picker_options&                       options,
	                           std::function<void(const std::string& key)> chosen):
	  m_dialog{dialog}, m_ctx{ctx}, m_chosen{std::move(chosen)}, m_review_step{options.review},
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
			  if(m_finished_key.has_value() && m_chosen)
			  {
				  if(!m_finished_removed.empty() && m_removed)
				  {
					  m_removed(m_finished_removed);
				  }
				  m_chosen(*m_finished_key);
			  }
		  });
	}

	void image_picker::build_tabs(const picker_options& options)
	{
		if(!options.show_choose_tab)
		{
			// One way in, so no tabs: a tablist of one tab is a control
			// that does nothing.
			build_add(add_panel(this, add_panel_id, nullptr, false), options.prefill_key);
			return;
		}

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
		build_add(m_add_panel, options.prefill_key);
		select_tab(options.initial_tab, false);

		if(m_review_step)
		{
			m_review = addNew<Wt::WContainerWidget>();
			m_review->setId("picker-review");
			m_review->setStyleClass("picker-review");
			m_review->hide();
		}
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
		finish(m_tiles[*m_picked].key);
	}

	void image_picker::open_review(const std::string& key)
	{
		m_status.clear();
		m_tab_list->hide();
		m_choose_panel->hide();
		m_add_panel->hide();
		m_review->clear();
		m_review->show();
		// The step's handlers are this widget's: the step lives inside it,
		// and goes with it when the next open clears the dialog.
		m_review_step(picker_review{.host    = m_review,
		                            .back    = [this] { close_review(); },
		                            .confirm = [this, key] { finish(key); },
		                            .report  = [this](const std::string& message) { m_status.report(message); }},
		              key);
	}

	void image_picker::close_review()
	{
		m_status.clear();
		// Hidden, not cleared: this runs inside the step's own Back button's
		// click, and the step is redrawn from scratch on the next Use.
		m_review->hide();
		m_tab_list->show();
		select_tab(picker_tab::choose, true);
		// Where the person was: the button that opened the step.
		m_use->setFocus();
	}

	void image_picker::receive_upload(const std::optional<std::string>& bytes)
	{
		// Add adds: a key already in the image list is refused, never
		// replaced, because that image may be another robot's or sponsor's.
		std::vector<std::string> notes;
		const auto error = submit_upload(m_ctx, m_upload, bytes, existing_key::refuse, &notes);
		if(!error.empty())
		{
			m_status.report(error);
			return;
		}
		m_finished_removed = notes_sentence(notes);
		finish(trim(m_upload.key.control->valueText().toUTF8()));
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
		dialog.set_title(options.title);
		// From scratch, every time: nothing a previous use left — a refusal,
		// a half-typed key, a search — survives into this one.
		dialog.content()->clear();
		dialog.content()->addNew<image_picker>(dialog, ctx, options, std::move(chosen));
		dialog.open();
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
				    open_image_picker(dialog, ctx,
				                      {.title   = title,
				                       .removed = [announce](const std::string& removed)
				                       {
					                       if(announce)
					                       {
						                       announce("Uploaded the image. " + removed);
					                       }
				                       }},
				                      [&dialog, control](const std::string& key)
				                      {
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
		return placed->count() > 0 ? dynamic_cast<Wt::WPushButton*>(placed->widget(0)) : nullptr;
	}
} // namespace admin
