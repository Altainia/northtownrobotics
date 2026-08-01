#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "contact/contact_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/content_db.hpp"
#include "content/page.hpp"
#include "media/media_db.hpp"

// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here — page controllers never change.
//
// Known types: "hero", "text", "cards", "gallery", "schedule", "upcoming",
// "alumni", "staff", "sponsors", "contact_form". An unknown type renders
// nothing and logs, so a bad fixture value degrades to a missing section
// rather than a broken page.
std::unique_ptr<Wt::WWidget> render_section(const section_entry&   section,
                                            content_db&            content,
                                            media_db&              media,
                                            contact_db&            contact_store,
                                            contact::rate_limiter& limiter,
                                            const std::string&     source_ip);
