#pragma once

#include <array>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>

#include "media/upload_guard.hpp"

namespace tasks
{
	enum class attachment_error
	{
		none,
		empty,
		too_large,
		// Sniffed as an image but the bytes are malformed, or claims an
		// image extension and is not one.
		not_an_image,
		// Not an image, and the extension is not on the allow-list.
		disallowed_type,
		// The client filename has no usable stem or extension.
		bad_name,
	};

	struct accepted_attachment
	{
		std::string kind;         // "jpeg" | "png" | the allow-listed extension, no dot
		std::string bytes;        // images are re-emitted stripped; others pass through
		std::string display_name; // the client's filename, base name only
	};

	inline constexpr std::size_t max_attachment_bytes = media::max_upload_bytes; // 8 MB

	// The allow-list for non-image attachments: what a robotics shop actually
	// attaches to a task — a CAD model, a drawing, a spreadsheet, a note.
	// This is the line between hosting those and hosting arbitrary
	// attacker-chosen bytes at a URL every board member can reach. It is a
	// list precisely so that growing it is a deliberate edit, never an
	// absent check.
	inline constexpr std::array<std::string_view, 6> allowed_extensions{"step", "stl", "f3d", "pdf", "csv", "txt"};

	// True when filename's extension — the substring after its LAST '.',
	// lowercased — is on the allow-list above. Case-insensitive, so a phone's
	// "IMG_1234.JPG" and a CAD tool's "part.STEP" both match on the letters
	// alone. Taking the last dot rather than the first means "part.step.html"
	// reads as an .html file wearing a decoy prefix, not a .step file: the
	// rightmost extension is the one a browser and a filesystem both agree
	// decides what the file is.
	bool is_allowed_extension(std::string_view filename);

	// Size, then sniff, then extension — in that order, and the order is
	// load-bearing. Sniff runs before the extension is ever consulted, so a
	// real image survives under any name (stripped of metadata, per
	// media::strip_metadata) and a file that merely claims an image
	// extension without being one is refused outright rather than falling
	// through to the allow-list as an inert blob under a name that lies
	// about it.
	std::expected<accepted_attachment, attachment_error>
	accept_attachment(const std::string& client_filename, std::string_view bytes);
} // namespace tasks
