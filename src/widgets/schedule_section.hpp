#pragma once

#include <Wt/WWidget.h>

#include <chrono>
#include <memory>
#include <optional>

#include "content/content_db.hpp"
#include "display/date_format.hpp"
#include "content/page.hpp"

// Renders section types "schedule" and "upcoming".
//
//   "upcoming" — events not yet ended, soonest first: a flat list, or, when
//                any has started, "Happening now" above "Coming up".
//   "schedule" — every event grouped by season, newest season first.
//
// Both read the same event table; they differ only in filter and grouping.
// `formats` is the reader's date order (render_context::formats). An event's
// starts_at is the wall time its editor typed, so its date is shown as is,
// never converted by zone, with its year when that is not the year of `now`
// in `zone` (display::event_when): neither view's heading says the year an
// event in January or next school year falls in.
//
// For the same reason "upcoming" places each event (content::phase_of) by
// the team's WALL clock: `now` turned into the wall time in `zone`
// (attendance::team_zone()). Compared with UTC, an evening event in a zone
// behind UTC dropped off the list hours before it started. With no zone
// configured, UTC's wall clock is the team's.
//
// `replacement`, for an event's preview: the row with its id is drawn as
// this entry instead, where its season and start put it ("upcoming" only
// until it has ended), or added when no listed row has its id (an event
// that is Not on site). It is drawn whether or not it is published: it is
// the event being previewed.
std::unique_ptr<Wt::WWidget> make_schedule_section(
  const section_entry& section, content_db& content, const display::date_format& formats,
  const std::chrono::time_zone* zone        = nullptr,
  std::chrono::sys_seconds      now         = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()),
  std::optional<event_entry>    replacement = {});
