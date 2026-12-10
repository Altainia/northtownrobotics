#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "media/image_source.hpp"
#include "media/media_db.hpp"

// Renders section type "alumni" from the tier 2 store.
//
// Alumni entries name real individuals, so they are provisioned with the media
// manifest and never committed. Only published entries are rendered, which
// gives per-person opt-in rather than all-or-nothing.
std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry& section, media_db& media);
// The people from `media`, their photos through `images` (a draft's preview).
std::unique_ptr<Wt::WWidget> make_alumni_section(const section_entry& section, media_db& media,
                                                 image_source& images);
