#pragma once

#include <Wt/WContainerWidget.h>

#include <memory>
#include <string_view>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"
#include "widgets/actor_check.hpp"
#include "widgets/render_context.hpp"

// /account/name: changing one's own display name without JavaScript (the
// accounts-names spec, "Changing your own name"), the page My account's Change
// name popup stands in for. The h1 and a ui::name_form whose Cancel links back
// to My account; once a name is saved, "Name changed." and a link back. A
// session without change_own_name gets the sentence and no form. Only for a
// signed-in session: northtown_app answers everyone else with the 404.
namespace ui
{
	inline constexpr std::string_view name_changed_message  = "Name changed.";
	inline constexpr std::string_view name_by_coach_message = "Your name can be changed by a coach.";

	// Holds references to the long-lived objects; `check` is the press's
	// sign-in re-check.
	std::unique_ptr<Wt::WContainerWidget> make_change_name_page(auth::user_db&      users,
	                                                            auth::session_data& session,
	                                                            actor_check         check);

	std::unique_ptr<Wt::WContainerWidget> make_change_name_page(const render_context& ctx);
} // namespace ui
