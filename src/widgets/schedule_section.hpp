#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/content_db.hpp"
#include "content/page.hpp"

// Renders section types "schedule" and "upcoming".
//
//   "upcoming" — future events only, soonest first, as a flat list.
//   "schedule" — every event grouped by season, newest season first.
//
// Both read the same event table; they differ only in filter and grouping.
std::unique_ptr<Wt::WWidget> make_schedule_section(const section_entry& section, content_db& content);
