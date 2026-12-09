#include "placement_form.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <memory>
#include <utility>

#include "admin/draft_checks.hpp"
#include "admin/placed_image_field.hpp"
#include "text.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	void add_placement_form(Wt::WContainerWidget* const           parent,
	                        const placement&                      initial,
	                        const bool                            album,
	                        const std::vector<std::string>&       also_shown_on,
	                        std::function<void(placement)>        done,
	                        std::function<void()>                 back)
	{
		auto* const form = parent->addNew<Wt::WContainerWidget>();
		form->setId("placement-form");
		form->setStyleClass("admin-form placement-form");

		if(initial.from_tray)
		{
			ui::add_paragraph(form,
			                  "Not yet on the site: this photo is in the tray. It goes on the site, with the words "
			                  "you write here, when this page is published.",
			                  "field-help")
			  ->setId("placement-tray-note");
		}
		else if(!also_shown_on.empty())
		{
			std::string places;
			for(const auto& place: also_shown_on)
			{
				places += places.empty() ? "" : ", ";
				places += place;
			}
			ui::add_paragraph(form, "Also shown on: " + places)->setId("placement-also-shown");
		}

		// Its words here, and here only: every other place that shows the
		// image keeps its own.
		// Decorative only first, then what it hides (Alt text and its hint),
		// then Credit outside that group, as add_place_fields asks.
		auto* const decorative = add_decorative_box(form, "placement-decorative", "placement-alt");
		decorative->setChecked(initial.decorative);
		auto* const alt_part = form->addNew<Wt::WContainerWidget>();
		alt_part->setStyleClass("place-alt-part");
		const auto alt =
		  add_form_field(alt_part, "placement-alt", "Alt text", std::make_unique<Wt::WLineEdit>(), false);
		alt.control->setValueText(Wt::WString::fromUTF8(initial.decorative ? std::string{} : initial.alt_text));
		auto* const alt_help = ui::add_paragraph(alt_part, "Describe what this image shows here.", "field-help");
		alt_help->setId("placement-alt-help");
		alt.control->setAttributeValue("aria-describedby", "placement-alt-help placement-alt-error");

		const auto credit =
		  add_form_field(form, "placement-credit", "Credit", std::make_unique<Wt::WLineEdit>(), false);
		credit.control->setValueText(Wt::WString::fromUTF8(initial.credit));
		ui::add_paragraph(form, "Optional. Who took the photo, if they should be named on the site.", "field-help")
		  ->setId("placement-credit-help");
		credit.control->setAttributeValue("aria-describedby", "placement-credit-help placement-credit-error");

		form_field caption;
		if(album)
		{
			caption = add_form_field(form, "placement-caption", "Caption", std::make_unique<Wt::WLineEdit>(), false);
			caption.control->setValueText(Wt::WString::fromUTF8(initial.caption));
		}

		auto* const actions = form->addNew<Wt::WContainerWidget>();
		actions->setStyleClass("admin-actions");
		if(back)
		{
			auto* const back_button = ui::add_button(actions, "Back", ui::button_kind::secondary, "placement-back");
			back_button->clicked().connect(std::move(back));
		}
		auto* const submit = ui::add_button(actions, "Use this image", ui::button_kind::primary, "placement-done");
		submit->clicked().connect(
		  [initial, album, alt, credit, decorative, caption, done = std::move(done)]
		  {
			  clear_field_error(alt);
			  const bool ticked   = decorative->isChecked();
			  const auto alt_text = ticked ? std::string{} : text::trim_copy(alt.control->valueText().toUTF8());
			  if(!ticked && alt_text.empty())
			  {
				  // A place is described or Decorative, never neither: a
				  // picture with no words is never drawn on the site.
				  set_field_error(alt, std::string{album ? undescribed_photo : undescribed_image});
				  alt.control->setFocus();
				  return;
			  }
			  placement out  = initial;
			  out.alt_text   = alt_text;
			  out.decorative = ticked;
			  out.credit     = text::trim_copy(credit.control->valueText().toUTF8());
			  out.caption    = caption.control != nullptr ? text::trim_copy(caption.control->valueText().toUTF8())
			                                              : std::string{};
			  done(std::move(out));
		  });
	}
} // namespace admin
