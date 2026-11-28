#pragma once

#include "widgets/ui_text.hpp"

#include <Wt/WContainerWidget.h>

#include <initializer_list>
#include <string>
#include <string_view>

// Wide content — the timeline, Team by day's chart, the record's calendar, a
// table with more columns than a phone has room for — scrolls sideways inside
// a box of its own, never the page.
//
// Before this there were five such boxes, each with its own subset of what
// one needs: the coach table's had no role and no tab stop, the corrections
// log's a fixed aria-label, Accounts' its own aria-label and the positioned
// ancestor, the chart's and the calendar's none of it, and the admin tables
// and the timeline put overflow-x on the <table> itself, where it does
// nothing (a table box does not scroll), so the page scrolled instead.
//
// What a box like this needs, every time:
//   - role="region", named by the visible text it belongs to
//     (aria-labelledby), so a screen reader announces what is in it;
//   - tabindex="0", so a keyboard can scroll it even when nothing inside is
//     focusable (axe: scrollable-region-focusable);
//   - .scroll-region (_base.scss): overflow-x: auto, and position: relative,
//     which makes it the containing block of every absolutely positioned
//     thing inside it. Without that, a .visually-hidden caption or header
//     cell (position: absolute) is placed against the page at its unscrolled
//     x, and the page scrolls sideways to reach it — the trap the admin tabs
//     and Accounts each fell into. A box whose tooltips must escape it (the
//     chart's and the calendar's are placed against a frame outside it) says
//     so in its own rule.
namespace ui
{
	// A scrolling region named by the element whose id is `labelled_by` (a
	// heading, or a table's caption; several ids, space-separated, are read
	// in order). `style` is added to .scroll-region.
	inline Wt::WContainerWidget* add_scroll_region(Wt::WContainerWidget* parent,
	                                               std::string_view      labelled_by,
	                                               std::string_view      style = {})
	{
		auto* const region = parent->addNew<Wt::WContainerWidget>();
		region->setStyleClass(style.empty() ? std::string{"scroll-region"} : "scroll-region " + std::string{style});
		region->setAttributeValue("role", "region");
		region->setAttributeValue("aria-labelledby", Wt::WString::fromUTF8(std::string{labelled_by}));
		region->setAttributeValue("tabindex", "0");
		return region;
	}

	// A table that scrolls inside its own region, named by its caption.
	// Returns the <tbody>, as add_table does; `region_out`, when given,
	// receives the region.
	inline Wt::WContainerWidget* add_scrolling_table(Wt::WContainerWidget*  parent,
	                                                 std::string_view       caption_text,
	                                                 Wt::WContainerWidget** header_row_out,
	                                                 std::string_view       style        = "admin-table",
	                                                 std::string_view       region_style = {},
	                                                 Wt::WContainerWidget** region_out  = nullptr)
	{
		// Named once the caption exists: Wt gives it its id.
		auto* const region  = add_scroll_region(parent, {}, region_style);
		auto* const rows    = add_table(region, caption_text, header_row_out, style);
		auto* const caption = dynamic_cast<Wt::WContainerWidget*>(rows->parent())->widget(0);
		region->setAttributeValue("aria-labelledby", caption->id());
		if(region_out != nullptr)
		{
			*region_out = region;
		}
		return rows;
	}

	inline Wt::WContainerWidget* add_scrolling_table(Wt::WContainerWidget*                    parent,
	                                                 std::string_view                         caption_text,
	                                                 std::initializer_list<const char* const> headers,
	                                                 std::string_view                         style = "admin-table")
	{
		Wt::WContainerWidget* header_row = nullptr;
		auto* const           rows       = add_scrolling_table(parent, caption_text, &header_row, style);
		for(const auto* const label: headers)
		{
			add_header_cell(header_row, label);
		}
		return rows;
	}
} // namespace ui
