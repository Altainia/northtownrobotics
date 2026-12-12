#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WJavaScript.h>

#include <string>
#include <string_view>

#include "content/page.hpp"

namespace admin
{
	// What a page section's bar in the editor says: its heading as typed
	// (trimmed), else its type's label and " (no heading)"; a type this
	// build does not know is "Unrecognized section".
	std::string section_summary(const section_entry& s);
	// The summary of a section with no heading: "<Type> (no heading)".
	std::string section_untitled(const std::string& type);
	// The label of a section's type, "Unrecognized section" for one this
	// build does not know.
	std::string section_type_label(const std::string& type);
	// Read after the summary, never shown: ", Text, section 1 of 2".
	std::string section_summary_suffix(const section_entry& s, std::size_t position, std::size_t count);

	// Which of a section's move buttons ("first", "earlier", "later",
	// "last") holds the focus after `which` moved it to position `to` (from
	// 0) of `count`: the one pressed, or its neighbour when the move left it
	// disabled at an end.
	std::string section_move_focus(std::string_view which, std::size_t to, std::size_t count);

	// Where the page editor's section list reaches the server from the
	// browser (resources/js/section_drag.js): built once in the editor's
	// constructor, outside what a rebuild clears. The browser calls
	// window.ntrSectionDrop(from, to, build) and window.ntrSectionToggle(id,
	// open), which this defines in its constructor (a session already running
	// scripts) and again in enableAjax() (a page load's upgrade), never
	// through a JSlot. `dropped` carries the lifted section's place in the
	// list (data-section-index), the 0-based place it takes and the build the
	// list was drawn in (data-section-build), so a drop lifted from a list
	// older than the last redraw is refused. `toggled` carries a section
	// wrapper's id (section-<id>) and 1 when it opened, 0 when it closed:
	// section_drag.js reports every section's toggle event through it.
	class section_list_bridge: public Wt::WContainerWidget
	{
	public:
		section_list_bridge();

		Wt::JSignal<int, int, int>&    dropped() { return m_drop; }
		Wt::JSignal<std::string, int>& toggled() { return m_toggle; }

	protected:
		void enableAjax() override;

	private:
		void define_functions();

		Wt::JSignal<int, int, int>    m_drop{this, "sectionDrop"};
		Wt::JSignal<std::string, int> m_toggle{this, "sectionToggle"};
	};
} // namespace admin
