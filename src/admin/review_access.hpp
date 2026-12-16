#pragma once

#include "auth/capability.hpp"
#include "auth/session_data.hpp"

namespace admin
{
	// Who may read what a draft changes, and so comment on one change of it
	// (review_comment_prefill, /tasks/<id>/comment/<n>/<change>): a drafter
	// or a site administrator. Header-only, so the tick's route verdict
	// (ui::route_verdict_for) asks the same question.
	inline bool may_view_changes(const auth::session_data& session)
	{
		return auth::can(session.capabilities, auth::capability::draft_content) ||
		       auth::can(session.capabilities, auth::capability::administer_site);
	}
} // namespace admin
