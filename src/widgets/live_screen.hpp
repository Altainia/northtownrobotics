#pragma once

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ui
{
	// What the browser said with a tick (northtown_app's liveTick JSignal,
	// window.ntrLiveTick): the id of the focused element (empty for none, or
	// one without an id) and the ids of the open popups holding work by
	// dialog.js's rule (ntrDialog.dirtyOpen). Only ever compared with ids
	// this site gave its own widgets, never written into a page.
	struct live_facts
	{
		std::string              focused_id;
		std::vector<std::string> dirty_dialogs;

		bool dialog_dirty(std::string_view id) const
		{
			return std::ranges::find(dirty_dialogs, id) != dirty_dialogs.end();
		}
	};

	// The space-separated id list the browser sends, as a vector.
	inline std::vector<std::string> split_ids(std::string_view text)
	{
		std::vector<std::string> out;
		while(!text.empty())
		{
			const auto space = text.find(' ');
			const auto word  = text.substr(0, space);
			if(!word.empty())
			{
				out.emplace_back(word);
			}
			if(space == std::string_view::npos)
			{
				break;
			}
			text.remove_prefix(space + 1);
		}
		return out;
	}

	// A screen that updates in place on each tick (spec
	// 2026-12-15-dynamic-updates-design.md): the task board, the account list.
	// It tells the application it is the current screen through
	// render_context::show_live(this) when it is built, and northtown_app's
	// live_tick calls live_update() once the sign-in and the viewer's
	// capabilities have been re-checked and found as drawn, after the header's
	// icons. live_update() compares its cheap change counters with what it
	// drew and redraws only the difference, never moving the focus (but for
	// the focused item following itself), closing a popup or touching typing.
	// The tick's live_facts are handed over first (set_live_facts), so a
	// screen can tell where the focus is and whether a popup holds typing.
	//
	// The application holds a non-owning pointer, forgotten whenever the
	// content area is replaced (every handle_path) and never followed once the
	// screen's widget has gone: a live_screen must be a Wt::WObject (a widget)
	// for show_live to keep it.
	class live_screen
	{
	public:
		virtual ~live_screen()     = default;
		virtual void live_update() = 0;

		void              set_live_facts(live_facts facts) { m_live_facts = std::move(facts); }
		const live_facts& current_live_facts() const { return m_live_facts; }

	private:
		live_facts m_live_facts;
	};
} // namespace ui
