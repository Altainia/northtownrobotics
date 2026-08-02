#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "render_context.hpp"

// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here — page controllers never change.
//
// Known types: "hero", "text", "cards", "gallery", "schedule", "upcoming",
// "alumni", "staff", "sponsors", "contact_form", "members_gate". An unknown
// type renders nothing and logs, so a bad fixture value degrades to a missing
// section rather than a broken page.
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx);
