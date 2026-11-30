#include "admin/worklist_pages.hpp"

#include <Wt/WAnchor.h>

#include "widgets/button.hpp"
#include "widgets/page_link.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		using ui::add_heading;
		using ui::add_paragraph;
		using ui::add_text;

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
			auto* const edit = action->addNew<Wt::WAnchor>(ui::page_link(hit.editor_path));
			ui::style_as_button(edit, ui::button_kind::secondary);
			add_text(edit, "Edit");
			// The visible word starts the accessible name (WCAG 2.5.3); the
			// rest tells the list's Edit links apart.
			add_text(edit, " " + hit.where, "visually-hidden");
		}
	}

	void add_image_list_problems(Wt::WContainerWidget* parent, bool unreadable, const std::vector<std::string>& errors)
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
