#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/media/people — staff and alumni. Tier 2: real people's names,
	// school email addresses and photo captions.
	//
	// Four rules this screen exists to hold, none of which is obvious from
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
	//
	//   ROWS ARE ADDRESSED BY IDENTITY, NOT POSITION — AND THAT IDENTITY MUST
	//   BE UNIQUE. A row's index shifts whenever another admin adds or
	//   removes a person between this screen's render and a click —
	//   reloading the manifest fresh before mutating (as every write path
	//   here does) fixes the document but not the index, so an index alone
	//   can silently rebind a save or a delete to whoever now occupies that
	//   slot. Every write path here captures the row's identity at render
	//   time instead — (name, role) for staff, (name, grad_year) for alumni,
	//   the same pairs media_scanner.cpp already treats as reconciliation
	//   identities — and refuses unless the freshly reloaded row at that
	//   index still carries it. That alone is not sufficient: validate_manifest
	//   has no duplicate rule for alumni (only for staff), so two rows can
	//   share an identity, and the row a concurrent edit leaves sitting at a
	//   captured index can match that identity by coincidence rather than by
	//   being the same row. staff_matches()/alumni_matches() in
	//   people_editor.cpp additionally refuse whenever the identity is not
	//   unique, in both the document this screen was built from and the one
	//   a click reloads — see that file for the reproduction this closed.
	std::unique_ptr<Wt::WWidget> make_people_editor(const render_context& ctx);
} // namespace admin
