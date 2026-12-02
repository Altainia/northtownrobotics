#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <optional>

#include "content/content_db.hpp"
#include "content/page.hpp"
#include "media/image_source.hpp"
#include "media/media_db.hpp"

// Renders section type "sponsors": every sponsor from content_db, grouped by
// the three tiers the design spec records — Business, Foundations, Education
// — in that order. Each tier gets an <h3> under the section's <h2>, and that
// heading always renders even when the tier currently has no sponsors — an
// empty tier is not the same as a missing one.
//
// A sponsor's logo comes from the tier-2 media store via its
// logo_asset_key (rendered through make_asset_image, so an unresolved key
// degrades to an accessible placeholder rather than a broken image). Its
// name becomes a link to its url unless the url is empty or starts with
// "NEEDS-INPUT" — a content gap recorded in content/sponsors.json, not a
// real link (see README.md's "Content gaps" section) — in which case the
// name renders as plain text instead.
std::unique_ptr<Wt::WWidget> make_sponsors_section(const section_entry& section, content_db& content, media_db& media,
                                                      const std::string& site_url);
// The logos through `images` (a draft's preview). Each logo is drawn after
// images.begin_item("sponsor-logo"), the placement its editor writes; with a
// `replacement`, only that sponsor's (every other card begins an empty item,
// so a logo it shares keeps the image list's alt text).
//
// `replacement`, for a sponsor's preview: the row with its id is drawn as
// this entry instead, in the tier and position it names, or added when no
// listed row has its id (a sponsor that is Not on site). It is drawn
// whether or not it is published: it is the sponsor being previewed.
std::unique_ptr<Wt::WWidget> make_sponsors_section(const section_entry& section, content_db& content,
                                                      image_source& images, const std::string& site_url,
                                                      std::optional<sponsor_entry> replacement = {});
