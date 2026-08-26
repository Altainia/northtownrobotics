#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/media/tasks — every file attached to a task on the board, newest
	// first, with the takedown that removes one.
	//
	// It sits under /admin/media beside people_editor because it is the same
	// kind of screen: tier-2, person-identifying content that somebody may
	// one day ask to have removed. A photograph attached to a task thread is
	// a student's photograph, and until this screen existed there was no way
	// to find one, let alone take it down.
	//
	// Six rules it exists to hold:
	//
	//   ARCHIVED TASKS ARE LISTED, AND MARKED. Not an oversight — archived
	//   tasks are precisely where old photographs accumulate, so a review
	//   screen that hid them would be useless for its own purpose. This is
	//   also the one caller that passes task_db::remove_attachment's
	//   `allow_archived`, for the same reason: a takedown request does not
	//   care that a task was frozen.
	//
	//   THE CONFIRM STEP IS NOT OPTIONAL. remove_attachment unlinks the file
	//   and there is no undo, unlike a comment's soft delete or a person's
	//   "Unpublish". One press of Remove must never be enough, and the
	//   confirmation is on the screen rather than in window.confirm, because
	//   the admin surface works with JavaScript off.
	//
	//   ALT TEXT IS OPTIONAL HERE, unlike the media manifest, whose startup
	//   gate refuses an empty one. This screen renders images that have none
	//   and must stay axe-clean doing it: an explicit alt="" plus a
	//   <figcaption> naming the file, exactly the shape comment_thread
	//   already uses. Never a description invented by this code.
	//
	//   AUTHORISATION IS READ FROM THE LIVE SESSION, NOT A SNAPSHOT.
	//   permissions::take_down_attachments gates the Remove control when the
	//   screen is built AND again inside the handler, both times off the
	//   auth::session_data this screen holds BY REFERENCE — the same thing
	//   page_editor and event_editor hold. An earlier version copied the
	//   capability set at construction and claimed the second check meant "a
	//   screen rendered before a coach's role changed must not act under the
	//   old rules"; it did not, because re-reading a copy returns the copy.
	//   Read the scope of what the reference does buy in attachment_review.cpp
	//   beside m_session, and note in particular that NOTHING here re-reads
	//   the actor's row from the database — a role changed under an open page
	//   still takes effect only on the next load. The route's own
	//   administer_site gate is belt to these braces, not a substitute: coach
	//   and admin happen to be the only roles holding both it and
	//   use_task_board today, and this control must not depend on that
	//   coincidence holding forever.
	//
	//   A FAILED UNLINK IS REPORTED, NOT SWALLOWED. task_db::remove_attachment
	//   hands back a tasks::takedown_result rather than a bool, and this
	//   screen says so in the error summary — with the path — when the row
	//   went and the file did not. /attachment/<id>.<kind> is served straight
	//   off disk without consulting the row, so an unlink that failed means
	//   the photograph is still served while the row that was the only way to
	//   list it here has gone. "The file was removed" would be false in
	//   exactly the case it matters most.
	//
	//   THE REASON FIELD IS PUBLISHED, AND PERMANENT. What a coach types into
	//   the confirm step's reason lands on the task's timeline as a
	//   task_field_change row, and task_editor::rebuild_history() is
	//   unconditional — every use_task_board holder reads it, not just
	//   coaches. Nothing in this codebase deletes a task_field_change or a
	//   task_event, so unlike a comment (which soft-deletes) it can never be
	//   edited or withdrawn. The field's own label says both, at length,
	//   because the natural thing to type when honouring a request about a
	//   student is that student's name.
	std::unique_ptr<Wt::WWidget> make_attachment_review(const render_context& ctx);
} // namespace admin
