#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/media/people — staff and alumni. Tier 2: real people's names,
	// school email addresses and photo captions.
	//
	// Three rules this screen exists to hold, none of which is obvious from
	// reading it:
	//
	//   NO REVISION HISTORY. Never call revision_db::record from here. A
	//   revision retains what a row used to say, which for tier-2 means
	//   retaining a name after someone has asked to be removed.
	//
	//   DELETING PURGES EVERY MANIFEST BACKUP. Not only the ones naming that
	//   person — all of them. A backup is a copy of the manifest, so a backup
	//   naming them is a retained record of exactly what they asked to have
	//   removed, and a selective scrub is one missed field away from an
	//   incomplete takedown with nothing to make the failure visible.
	//
	//   UNPUBLISHING IS THE OTHER ANSWER, and stays available unchanged, for
	//   the case where the data may be wanted again.
	std::unique_ptr<Wt::WWidget> make_people_editor(const render_context& ctx);
} // namespace admin
