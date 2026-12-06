#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace media
{
	enum class image_kind
	{
		jpeg,
		png,
		webp,
		svg,
	};

	// Type by magic bytes, NEVER by extension. A .png that is not a PNG is
	// refused: an extension is attacker-chosen, and a browser told a file is an
	// image when it is markup is the whole of stored XSS.
	//
	// JPEG, PNG, WebP and SVG are uploadable. An SVG is rebuilt from an
	// allow-list by clean_svg (media/svg_clean.hpp), but that cleaner is a
	// second layer, not the boundary: an XML sanitiser against a script vector
	// is a well-known way to be almost right, so every served SVG — cleaned,
	// or placed in the store by hand — is made inert by the CSP on every media
	// response, and that header stays.
	std::optional<image_kind> sniff(std::string_view bytes);

	// How many leading bytes a caller reads from a file before handing them to
	// sniff. Every first-bytes read uses this, never its own number: a rule
	// that needs more than a caller read would see a short prefix and answer
	// "not an image" for a file that is one.
	inline constexpr std::size_t sniff_prefix_bytes = 4096;

	// 8 MB: what may be STORED, checked after a raster is resized
	// (image_shrink.hpp's max_received_bytes is what may be received, below the
	// max-request-size in wt_config.template.xml — so the refusal, which can
	// explain itself, is what a coach hits first rather than Wt's, which cannot).
	inline constexpr std::size_t max_upload_bytes = 8u * 1024u * 1024u;

	std::string extension_for(image_kind kind);

	// Derived from the asset key, never taken from the client. No upload can
	// name a path, and no upload can name a person.
	//
	// std::nullopt when the slugified stem is empty — an asset key that is
	// empty or entirely punctuation would otherwise produce a bare extension
	// like ".png", which is a hidden file with no name on disk, not a refusal.
	//
	// Distinct keys can still slugify to the SAME filename ("robot.tim.hero"
	// and "robot!tim@hero" both become "robot-tim-hero.png"): this function
	// cannot see the manifest and has no way to detect that collision. The
	// caller must check the generated path is not already claimed by a
	// DIFFERENT asset key before writing, or the second upload silently
	// overwrites the first's image and an unrelated manifest entry starts
	// rendering someone else's photograph.
	std::optional<std::string> filename_for(const std::string& asset_key, image_kind kind);

	struct strip_result
	{
		// The re-emitted image. Empty when error is non-empty.
		std::string bytes;
		// Non-empty means refused. Names the rule, so a coach can act on it.
		std::string error;
		// Plain phrases naming something removed that a person might notice
		// ("an embedded picture"), each once. Only clean_svg fills it; it is
		// always empty for JPEG, PNG and WebP, whose removals are metadata
		// nobody sees.
		std::vector<std::string> notes;
	};

	// Re-emit the image from its image-critical segments only, discarding all
	// metadata.
	//
	// Phone photographs carry GPS coordinates, timestamps and camera serial
	// numbers. Publishing a student's photograph with home-address-precision
	// GPS attached would be a worse privacy failure than anything the tier
	// split was built to prevent, and making upload easy makes it likelier.
	//
	// Hand-rolled rather than delegated to an image library: libvips or
	// ImageMagick would strip metadata as a side effect of re-encoding, but
	// they are heavyweight for a project whose entire dependency list is Wt,
	// OpenSSL and libcmark, and re-encoding loses quality on every upload. The
	// cost of hand-rolling is that this parses untrusted binary, which is why
	// tests/test_upload_guard.cpp covers truncated, malformed and adversarial
	// inputs at length.
	strip_result strip_jpeg(std::string_view input);

	strip_result strip_png(std::string_view input);

	// Walks the RIFF chunks and keeps VP8 , VP8L, VP8X, ALPH, ANIM and ANMF
	// (each ANMF's own nested chunks filtered the same way). ICCP, EXIF, XMP
	// and every unknown chunk are dropped — ICCP by the policy strip_png
	// already applies to iCCP. VP8X's ICC, EXIF and XMP flags are cleared and
	// the RIFF size recomputed. Picture data is copied, never re-encoded.
	strip_result strip_webp(std::string_view input);

	// Sniffs, then dispatches. The single entry point every caller outside this
	// file uses: a caller that picked the stripper itself would be a caller
	// deciding an image's type, and type is decided by magic bytes here and
	// nowhere else.
	strip_result strip_metadata(std::string_view input);

	// "" for no notes, else "Removed from the SVG: an embedded picture; a
	// font." — the sentence every announcement after an upload, an adoption or
	// a task attachment appends, so nothing the cleaner removed goes unsaid.
	std::string notes_sentence(const std::vector<std::string>& notes);
} // namespace media
