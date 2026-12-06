#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "media/upload_guard.hpp"
#include "tasks/attachment_limits.hpp"

namespace tasks
{
	// Why an attachment was refused. A struct around the reason so that a
	// refusal the site's image pipeline wrote (media::prepare_upload's
	// sentence: the SVG cleaner's rule, a 40 MB image, a photo still over 8 MB
	// after shrinking) reaches the member in the site's own words, never
	// re-worded here. `attachment_error::too_large` and friends still name
	// the reasons, and a refusal compares equal to its reason.
	struct attachment_error
	{
		enum reason
		{
			empty,
			// Over the board's limit (a file that is not an image; sentence
			// empty: the caller knows the limit and says it) or over the
			// site's 40 MB for an image (sentence set).
			too_large,
			// Claims an image extension and its bytes are not that image.
			not_an_image,
			// Not an image, and the extension is not on the allow-list.
			disallowed_type,
			// The client filename has no usable stem or extension.
			bad_name,
			// An image the site's pipeline refused for another reason: the
			// SVG cleaner (a script, a DOCTYPE, nothing drawable…), an image
			// that does not decode, one still over 8 MB after shrinking.
			image_refused,
		};

		reason why{empty};
		// media::prepare_upload's sentence, for a refusal it made; else "".
		std::string sentence;

		friend bool operator==(const attachment_error& error, reason r) { return error.why == r; }
	};

	struct accepted_attachment
	{
		std::string kind;         // "jpeg" | "png" | "webp" | "svg" | the allow-listed extension, no dot
		std::string bytes;        // images as the site's pipeline stores them; others pass through
		std::string display_name; // the client's filename, base name only
		// What the SVG cleaner removed that a person would notice
		// (media::strip_result::notes), for media::notes_sentence; empty for
		// everything else.
		std::vector<std::string> notes{};
	};

	// The allow-list for non-image attachments: what a robotics shop actually
	// attaches to a task — a CAD model, a drawing, a spreadsheet, a note.
	// This is the line between hosting those and hosting arbitrary
	// attacker-chosen bytes at a URL every board member can reach. It is a
	// list precisely so that growing it is a deliberate edit, never an
	// absent check.
	inline constexpr std::array<std::string_view, 6> allowed_extensions{"step", "stl", "f3d", "pdf", "csv", "txt"};

	// Sniff, then extension — in that order, and the order is load-bearing.
	// Sniff runs before the extension is ever consulted, so a real image
	// survives under any name and a file that merely claims an image
	// extension without being one is refused outright rather than falling
	// through to the allow-list as an inert blob under a name that lies
	// about it.
	//
	// An image (JPEG, PNG, WebP or SVG, by its bytes) is handled exactly as
	// the site's image uploads are, by the same function,
	// media::prepare_upload: 40 MB received, camera details stripped, a
	// raster shrunk and stored at no more than 8 MB, an SVG rebuilt by
	// media::clean_svg (its notes in `notes`). Alt text is not this
	// function's question: it stays optional on an attachment.
	//
	// Anything else must be on the allow-list and at most
	// `max_non_image_bytes` (the board's limit), stored byte for byte.
	std::expected<accepted_attachment, attachment_error>
	accept_attachment(const std::string& client_filename, std::string_view bytes, std::size_t max_non_image_bytes);
} // namespace tasks
