#pragma once

namespace ui
{
	// A screen that updates in place on each tick (spec
	// 2026-12-15-dynamic-updates-design.md): the task board, the account list.
	// It tells the application it is the current screen through
	// render_context::show_live(this) when it is built, and northtown_app's
	// live_tick calls live_update() once the sign-in and the viewer's
	// capabilities have been re-checked and found as drawn, after the header's
	// icons. live_update() compares its cheap change counters with what it
	// drew and redraws only the difference, never moving the focus (but for
	// the focused item following itself), closing a popup or touching typing.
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
	};
} // namespace ui
