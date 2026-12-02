#include "placement_form.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <memory>
#include <utility>

#include "text.hpp"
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
			                  "Not yet on the site: this photo is in the tray. It goes on the site, with the alt "
			                  "text you write here, when this page is published.",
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

		const auto alt = add_form_field(form, "placement-alt", "Alt text, as used here",
		                                std::make_unique<Wt::WLineEdit>(), initial.from_tray);
		alt.control->setValueText(Wt::WString::fromUTF8(initial.alt_text));
		auto* const alt_help = ui::add_paragraph(
		  form,
		  initial.from_tray
		    ? "Say what the photo shows, for someone who cannot see it."
		    : "Say what the image shows, for someone who cannot see it. Changing the words changes them "
		      "everywhere this image is shown, once this page is published.",
		  "field-help");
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
		  [initial, alt, credit, caption, done = std::move(done)]
		  {
			  clear_field_error(alt);
			  const auto alt_text = text::trim_copy(alt.control->valueText().toUTF8());
			  if(initial.from_tray && alt_text.empty())
			  {
				  // The one place its words can come from: the tray holds
				  // none, and a picture with no alt text never goes on the site.
				  set_field_error(alt, "A photo not yet on the site needs alt text: say what it shows.");
				  alt.control->setFocus();
				  return;
			  }
			  placement out = initial;
			  out.alt_text  = alt_text;
			  out.credit    = text::trim_copy(credit.control->valueText().toUTF8());
			  out.caption   = caption.control != nullptr ? text::trim_copy(caption.control->valueText().toUTF8())
			                                             : std::string{};
			  done(std::move(out));
		  });
	}
} // namespace admin
