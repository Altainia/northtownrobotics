#pragma once

#include <Wt/WWidget.h>

#include <algorithm>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "widgets/focus.hpp"

namespace ui
{
	// Where the focus goes when the header control holding it leaves the page:
	// a control by its id, or, with no id, the page's own heading
	// (focus_heading_in_place on the site's <main>). Never <body>.
	struct focus_target
	{
		std::string control_id;

		bool operator==(const focus_target&) const = default;
	};

	// One control in the member area (a link: member-documents, member-tasks,
	// member-attendance, member-admin; the mail icon; the bell): the id the
	// focus is given back to, and the widget whose subtree may hold it (the
	// bell's toggle, or a row of its open panel).
	struct header_control
	{
		std::string  focus_id;
		Wt::WWidget* widget{nullptr};
	};

	// The mail icon is hiding with the focus inside it: to the bell beside it
	// when that is shown, else to the heading.
	inline focus_target focus_after_mail_hides(bool bell_shown)
	{
		return bell_shown ? focus_target{"notification-toggle"} : focus_target{};
	}

	// Which of `controls` holds `focus_id`, the element the browser last
	// reported focused: that control's own focus id, or nullopt when the
	// focus is outside them all (or the browser reported none).
	inline std::optional<std::string> control_holding(std::string_view                  focus_id,
	                                                  std::span<const header_control> controls)
	{
		if(focus_id.empty())
		{
			return std::nullopt;
		}
		const std::string id{focus_id};
		for(const auto& control: controls)
		{
			if(control.widget != nullptr && (control.widget->id() == id || control.widget->findById(id) != nullptr))
			{
				return control.focus_id;
			}
		}
		return std::nullopt;
	}

	// After populate_member_area rebuilt the header: nothing when the focus
	// was not in a control it removed (`was`); else the same control in the
	// new header when it is shown there (`shown_now`, the focus ids of the
	// new header's visible controls); else, for the mail icon, its own rule
	// on hiding (focus_after_mail_hides), so the two never disagree; else
	// the heading.
	inline std::optional<focus_target> focus_after_rebuild(const std::optional<std::string>& was,
	                                                       std::span<const std::string>      shown_now)
	{
		if(!was)
		{
			return std::nullopt;
		}
		const auto shown = [shown_now](std::string_view id) {
			return std::ranges::find(shown_now, id) != shown_now.end();
		};
		if(shown(*was))
		{
			return focus_target{*was};
		}
		if(*was == "mail-toggle")
		{
			return focus_after_mail_hides(shown("notification-toggle"));
		}
		return focus_target{};
	}

	// Moves the focus there, in this response, without scrolling.
	inline void move_focus(const focus_target& target)
	{
		if(target.control_id.empty())
		{
			focus_heading_in_place("main-content");
		}
		else
		{
			focus_in_place({target.control_id});
		}
	}
} // namespace ui
