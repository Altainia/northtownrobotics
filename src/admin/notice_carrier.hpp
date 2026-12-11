#pragma once

#include <optional>
#include <string>
#include <utility>

namespace admin
{
	// What an admin page without JavaScript leaves for the screen it goes
	// back to: a sentence to announce and the id of the control to focus
	// (the people editor's Add, render_context::carry_notice). Owned by
	// northtown_app, which takes it once at the top of every handle_path and
	// forgets it when a sign-in ends, so the next screen says it or nothing
	// does.
	struct carried_notice
	{
		std::string text;
		std::string focus_id;
	};

	class notice_carrier
	{
	public:
		void leave(std::string text, std::string focus_id)
		{
			if(text.empty())
			{
				m_held.reset();
				return;
			}
			m_held = carried_notice{std::move(text), std::move(focus_id)};
		}

		std::optional<carried_notice> take() { return std::exchange(m_held, std::nullopt); }

		void forget() { m_held.reset(); }

	private:
		std::optional<carried_notice> m_held;
	};
} // namespace admin
