#pragma once

#include <utility>

namespace ui
{
	// Whether the member area's header badges (the bell, the mail icon) still
	// hold the load they made when they were built, in this same event.
	//
	// Each badge loads once in its constructor. northtown_app rebuilds the
	// member area (populate_member_area) at the session's start, at sign-in,
	// at sign-out and on a demotion found in handle_path, and handle_path
	// then refreshes the badges on its own account; straight after a rebuild
	// that second load reads exactly what the first did. built() marks the
	// rebuild, refresh_unless_fresh() skips that one refresh, and
	// event_started() (northtown_app::notify, before each event) forgets the
	// mark, so a rebuild in one event never spares a refresh in the next.
	class member_area_freshness
	{
	public:
		// populate_member_area built the badges, each loaded once.
		void built() { m_fresh = true; }

		// A new event: whatever the badges loaded was for an earlier one.
		void event_started() { m_fresh = false; }

		// Runs `refresh` unless the badges were built in this event and not
		// yet asked since; either way the next call in the same event runs
		// it.
		template<typename Refresh>
		void refresh_unless_fresh(Refresh&& refresh)
		{
			if(!std::exchange(m_fresh, false))
			{
				std::forward<Refresh>(refresh)();
			}
		}

	private:
		bool m_fresh{false};
	};
} // namespace ui
