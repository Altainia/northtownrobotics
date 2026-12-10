#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string_view>

#include "content/page.hpp"
#include "media/image_source.hpp"
#include "render_context.hpp"

// Maps section_entry::type to a widget. Adding a section type means adding a
// renderer here AND an entry in content/section_types.hpp — the registry is
// the inventory, and it is what the admin editor enumerates. An unregistered
// type renders nothing and logs, so a bad fixture value degrades to a missing
// section rather than a broken page.
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx);

// The id of a content page's one h1, its title (content_page.cpp): what a
// gallery's strip is named by when the section's own heading is cleared.
inline constexpr std::string_view content_page_title_id = "content-page-title";
// Whether a section is drawn for visitors or inside an editor's preview. A
// preview draws the two sections that act (the contact form, which files a
// real inbox message, and the member sign-in, which signs in and takes over
// the page's h1) as a short static stand-in instead; everything else is the
// same.
enum class render_mode
{
	live,
	preview,
};

// What a page's sections are numbered by among themselves, kept by the page
// across its sections: the galleries whose heading is cleared, each strip
// named by the page's title and "Photos", "Photos 2"…, so two such strips on
// one page never share a name.
struct section_numbering
{
	int unnamed_strips{0};
};

// Its images through `images`: the live image list above (live_images), a
// draft's overlay for a preview (draft_images). `numbering`, when given, is
// the page's (content_page); without it the section is numbered alone.
std::unique_ptr<Wt::WWidget> render_section(const section_entry& section, const render_context& ctx,
                                            image_source& images, render_mode mode = render_mode::live,
                                            section_numbering* numbering = nullptr);
