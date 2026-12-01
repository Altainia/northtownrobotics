#pragma once

#include <Wt/WWidget.h>

#include <memory>

#include "content/page.hpp"
#include "media/image_source.hpp"
#include "render_context.hpp"

// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here AND an entry in content/section_types.hpp — the registry is
// the inventory, and it is what the admin editor enumerates. An unregistered
// type renders nothing and logs, so a bad fixture value degrades to a missing
// section rather than a broken page.
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx);
// Its images through `images`: the live image list above (live_images), a
// draft's overlay for a preview (draft_images).
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx, image_source& images);
