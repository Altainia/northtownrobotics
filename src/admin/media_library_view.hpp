#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>

#include "widgets/render_context.hpp"

namespace admin
{
	// /admin/media, the image library (spec 2026-12-11-media-library-album-
	// editor-design.md, "The library"), and its two pages without
	// JavaScript: `path` is /admin/media and anything library_view_from reads
	// after it, /admin/media/new (the upload form) or /admin/media/image/<key>
	// (one image's details). Null, the site's 404, for any other path under
	// /admin/media and for an image key the image list lacks.
	std::unique_ptr<Wt::WWidget> make_media_library(const std::string& path, const render_context& ctx);

	// /admin/media/image/<key>: the page one image's tile links to without
	// JavaScript.
	std::string library_image_path(const std::string& key);
} // namespace admin
