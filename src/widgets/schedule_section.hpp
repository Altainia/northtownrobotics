#pragma once

#include <Wt/WWidget.h>

#include <chrono>
#include <memory>

#include "content/content_db.hpp"
#include "display/date_format.hpp"
#include "content/page.hpp"

// Renders section types "schedule" and "upcoming".
//
//   "upcoming" — future events only, soonest first, as a flat list.
//   "schedule" — every event grouped by season, newest season first.
//
// Both read the same event table; they differ only in filter and grouping.
// `formats` is the reader's date order (render_context::formats). An event's
// starts_at is the wall time its editor typed, so its date is shown as is,
// never converted by zone.
//
// For the same reason "upcoming" compares starts_at with the team's WALL
// clock: `now` turned into the wall time in `zone` (attendance::team_zone()).
// Compared with UTC, an evening event in a zone behind UTC dropped off the
// list hours before it started. With no zone configured, UTC's wall clock.
std::unique_ptr<Wt::WWidget> make_schedule_section(
  const section_entry& section, content_db& content, const display::date_format& formats,
  const std::chrono::time_zone* zone = nullptr,
  std::chrono::sys_seconds      now  = std::chrono::floor<std::chrono::seconds>(std::chrono::system_clock::now()));
