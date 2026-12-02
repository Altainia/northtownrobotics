#pragma once

#include <Wt/WContainerWidget.h>

#include <functional>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"

namespace admin
{
	// The step after an image is chosen for a place (drafts spec §4): the
	// questions a placement answers, asked where the image is used.
	//
	// - Alt text as used here ("placement-alt"), starting from `initial`'s:
	//   the image list's words for a listed image, empty for a photo still in
	//   the tray, which cannot go on without them (Done refuses, on the field).
	// - Credit ("placement-credit"), empty unless `initial` has one: never
	//   filled from the uploader, because crediting a student publicly is the
	//   drafter's choice.
	// - Caption ("placement-caption"), only when `album`: captions live on
	//   album rows, and a section image has none.
	// - "Also shown on: Home, FRC" ("placement-also-shown"), when
	//   `also_shown_on` names any place: under model A an alt text rewritten
	//   here reaches every place the image appears once published. The caller
	//   passes published places only (drafts spec anti-goals).
	//
	// Done ("placement-done") calls `done` with `initial`'s where, key and
	// from_tray and the answers trimmed. Back ("placement-back"), when `back`
	// is given, sits beside it.
	void add_placement_form(Wt::WContainerWidget*                 parent,
	                        const placement&                      initial,
	                        bool                                  album,
	                        const std::vector<std::string>&       also_shown_on,
	                        std::function<void(placement)>        done,
	                        std::function<void()>                 back = {});
} // namespace admin
