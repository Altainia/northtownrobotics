#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "media/image_source.hpp"
#include "media/media_db.hpp"

// Renders section type "staff" from the tier 2 store.
//
// Staff contacts name real individuals — Task 14 originally transcribed them
// straight into content/pages.json, which put two people's names and school
// email addresses permanently into version history. They get exactly the
// alumni treatment instead: provisioned with the media manifest and never
// committed. Only published entries are rendered, which gives per-person
// opt-out.
std::unique_ptr<Wt::WWidget> make_staff_section(const section_entry& section, media_db& media);
// The people from `media`, their photos through `images` (a draft's preview).
std::unique_ptr<Wt::WWidget> make_staff_section(const section_entry& section, media_db& media,
                                                image_source& images);
