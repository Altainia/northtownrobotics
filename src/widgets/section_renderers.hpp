#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "media/media_db.hpp"

// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here — page controllers never change.
//
// Known types: "hero", "text", "cards", "gallery". Types handled elsewhere
// ("schedule", "alumni", "contact_form") are registered by their own tasks.
// An unknown type renders nothing and logs, so a bad fixture value degrades
// to a missing section rather than a broken page.
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, media_db& media);
