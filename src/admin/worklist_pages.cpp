#include "admin/worklist_pages.hpp"

#include <Wt/WAnchor.h>

#include <cctype>
#include <format>

#include "admin/media_worklist.hpp"
#include "attendance/team_clock.hpp"
#include "widgets/button.hpp"
#include "widgets/date_text.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		using ui::add_heading;
		using ui::add_paragraph;
		using ui::add_text;

		// A page link to an editor, landing on `anchor` in it (none: its top).
		// Built on bookmark_url, as every link that appends a fragment is.
		Wt::WLink with_anchor(const std::string& path, const std::string& anchor)
		{
			return Wt::WLink{Wt::LinkType::Url,
			                 anchor.empty() ? ui::bookmark_url(path) : ui::bookmark_url(path) + "#" + anchor};
		}

		// A section labelled by its own heading, as each image list's is.
		Wt::WContainerWidget* add_section(Wt::WContainerWidget* parent, const std::string& id,
		                                  const std::string& heading)
		{
			auto* const section = parent->addNew<Wt::WContainerWidget>();
			section->setHtmlTagName("section");
			section->setId(id);
			section->setStyleClass("worklist");
			add_heading(section, "h2", heading)->setId(id + "-heading");
			section->setAttributeValue("aria-labelledby", id + "-heading");
			return section;
		}
	} // namespace

	void add_needs_input_list(Wt::WContainerWidget* parent, const std::vector<needs_input_hit>& hits)
	{
		auto* const section = add_section(parent, "dashboard-needs-input", "Text marked NEEDS-INPUT");
		if(hits.empty())
		{
			add_paragraph(section, "Nothing on the site is marked NEEDS-INPUT.")->setId("dashboard-needs-input-empty");
			return;
		}

		add_paragraph(section,
		              "Each place below still carries the NEEDS-INPUT marker, which stands in for something the "
		              "team has not supplied yet. Open its editor to replace the marker with the real text, or "
		              "to take out what is not needed.");

		auto* const list = section->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("worklist-list");
		for(const auto& hit: hits)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("worklist-row");

			auto* const details = item->addNew<Wt::WContainerWidget>();
			details->setStyleClass("worklist-details");
			add_text(details, hit.where, "worklist-key");
			add_text(details, hit.count == 1 ? std::string{"1 marker"} : std::to_string(hit.count) + " markers",
			         "worklist-meta");

			auto* const action = item->addNew<Wt::WContainerWidget>();
			action->setStyleClass("worklist-action");
			// A page link: it works without JavaScript and in a new tab.
			auto* const edit = action->addNew<Wt::WAnchor>(with_anchor(hit.editor_path, hit.anchor));
			ui::style_as_button(edit, ui::button_kind::secondary);
			add_text(edit, "Edit");
			// The visible word starts the accessible name (WCAG 2.5.3); the
			// rest tells the list's Edit links apart.
			add_text(edit, " " + hit.where, "visually-hidden");
		}
	}

	void add_descriptions_list(Wt::WContainerWidget* parent, const std::vector<image_reference>& places)
	{
		auto* const section = add_section(parent, "dashboard-descriptions", "Images with no description");
		if(places.empty())
		{
			add_paragraph(section, "Every image on the site is described.")->setId("dashboard-descriptions-empty");
			return;
		}

		add_paragraph(section,
		              "Each place below shows an image with no alt text and Decorative not ticked, so visitors "
		              "see nothing there. Open its editor to say what the image shows in that place, or to tick "
		              "Decorative.");

		auto* const list = section->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");
		list->setStyleClass("worklist-list");
		for(const auto& place: places)
		{
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("worklist-row");

			auto* const details = item->addNew<Wt::WContainerWidget>();
			details->setStyleClass("worklist-details");
			add_text(details, place.label, "worklist-key");
			add_text(details, place.key, "worklist-meta");
			add_text(details, words_summary(place.words.value_or(media::place_words{})), "worklist-meta");

			auto* const action = item->addNew<Wt::WContainerWidget>();
			action->setStyleClass("worklist-action");
			// An album no page or robot shows has no editor: its words can
			// be changed only once a gallery shows it.
			if(place.edit_path.empty())
			{
				add_text(action, "No editor: show this album in a gallery to describe it.", "worklist-meta");
				continue;
			}
			// A page link: it works without JavaScript and in a new tab.
			auto* const edit = action->addNew<Wt::WAnchor>(with_anchor(place.edit_path, use_anchor(place)));
			ui::style_as_button(edit, ui::button_kind::secondary);
			add_text(edit, "Edit");
			// The visible word starts the accessible name (WCAG 2.5.3); the
			// rest tells the list's Edit links apart.
			add_text(edit, " " + place.label + ", " + place.key, "visually-hidden");
		}
	}

	void add_drafts_list(Wt::WContainerWidget* parent, const std::vector<draft_row>& rows,
	                     const display::date_format& formats)
	{
		auto* const section = add_section(parent, "dashboard-drafts", "Saved drafts");
		if(rows.empty())
		{
			add_paragraph(section, "No drafts are waiting for review.")->setId("dashboard-drafts-empty");
			return;
		}

		add_paragraph(section,
		              "Each draft below is saved work that is not on the site yet. Open one to read it, change it or "
		              "preview it; a coach publishes it.");

		auto* const       body = ui::add_scrolling_table(section, "Every saved draft, newest first",
		                                                 {"Item", "Kind", "On the site", "Last saved by", "Saved",
		                                                  "Tray photos", "NEEDS-INPUT", "Preview", "Changes"});
		const auto* const zone = attendance::team_zone().value_or(nullptr);
		for(const auto& row: rows)
		{
			// The kind as well as the id: a page and a robot may share an id.
			const auto  id = std::format("{}-{}", to_string(row.kind), row.entity_id);
			auto* const tr = ui::add_row(body);
			tr->setId("draft-row-" + id);

			// The row is named by its item, as a row header.
			auto* const item = tr->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("th");
			item->setAttributeValue("scope", "row");
			// A page link: it works without JavaScript and in a new tab.
			auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(row.editor_path));
			add_text(link, row.title);

			// What it is, in a word: a page and a robot may share a title.
			auto kind    = std::string{to_string(row.kind)};
			kind.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(kind.front())));
			ui::add_cell(tr, kind)->setId("draft-kind-" + id);

			auto* const state = ui::add_data_cell(tr);
			add_text(state, row.live ? "Live" : "Not on site",
			         row.live ? "state-pill state-pill-live" : "state-pill state-pill-off");
			// Sent back to its author: a state of the draft, in words.
			if(row.sent_back)
			{
				add_text(state, " ");
				add_text(state, "Sent back", "state-pill state-pill-draft")->setId("draft-sent-back-" + id);
			}

			ui::add_cell(tr, row.saved_by);
			ui::add_cell(tr, ui::short_when(row.saved_at, formats, zone));
			ui::add_cell(tr, std::to_string(row.tray_photos))->setId("draft-tray-" + id);
			ui::add_cell(tr, std::to_string(row.needs_input))->setId("draft-needs-input-" + id);

			// The submitted draft as a visitor would see it, named by its
			// item so each row's link reads apart from the others'.
			auto* const preview_cell = ui::add_data_cell(tr);
			auto* const preview      = preview_cell->addNew<Wt::WAnchor>(ui::page_link(row.preview_path));
			preview->setId("draft-preview-" + id);
			add_text(preview, "Preview");
			add_text(preview, " " + row.title, "visually-hidden");

			auto* const changes_cell = ui::add_data_cell(tr);
			auto* const changes = changes_cell->addNew<Wt::WAnchor>(ui::page_link(row.editor_path + "/changes/draft"));
			changes->setId("draft-changes-" + id);
			add_text(changes, "Changes");
			add_text(changes, " " + row.title, "visually-hidden");
		}
	}

	void add_image_list_problems(Wt::WContainerWidget* parent, bool unreadable,
	                             const std::vector<std::string>& errors)
	{
		auto* const section = add_section(parent, "dashboard-problems", "The image list");
		if(unreadable)
		{
			add_paragraph(section,
			              "The image list (media/manifest.json) could not be read, so the images that are missing, "
			              "unused or not in the list cannot be worked out, and no image can be added or changed "
			              "until it is fixed.")
			  ->setId("dashboard-images-unreadable");
		}
		else if(!errors.empty())
		{
			add_paragraph(section,
			              "The image list (media/manifest.json) has errors, so no change to it can be saved until "
			              "they are fixed:")
			  ->setId("dashboard-images-invalid");
			auto* const list = section->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setId("dashboard-problems-list");
			for(const auto& error: errors)
			{
				auto* const item = list->addNew<Wt::WContainerWidget>();
				item->setHtmlTagName("li");
				add_text(item, error);
			}
		}
		else
		{
			add_paragraph(section, "The image list has no problems.")->setId("dashboard-problems-empty");
			return;
		}

		auto* const media = section->addNew<Wt::WAnchor>(ui::page_link(std::string{path_for(screen::media)}));
		media->setId("dashboard-problems-media");
		ui::set_plain_text(media, "Open Media to fix it");
	}
} // namespace admin
