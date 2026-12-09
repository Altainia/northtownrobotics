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
	// - Decorative only ("placement-decorative", placed_image_field.hpp's
	//   add_decorative_box, with its hint): ticked, Alt text is hidden and
	//   cleared. First, as in every place's fields.
	// - Alt text ("placement-alt", hint "Describe what this image shows
	//   here."), starting from `initial`'s: this place's own words for the
	//   image, never another place's.
	// - Credit ("placement-credit"), empty unless `initial` has one: never
	//   filled from the uploader, because crediting a student publicly is the
	//   drafter's choice.
	// - Caption ("placement-caption"), only when `album`: captions live on
	//   album rows, and a section image has none.
	// - "Also shown on: Home, FRC" ("placement-also-shown"), when
	//   `also_shown_on` names any place, each of which keeps its own words.
	//   The caller passes published places only (drafts spec anti-goals).
	//
	// Done refuses, on Alt text, a place neither described nor Decorative
	// ("Describe this image, or tick Decorative.", or "photo" when `album`).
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
