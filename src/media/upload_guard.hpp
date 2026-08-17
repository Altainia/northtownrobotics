#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace media
{
	enum class image_kind
	{
		jpeg,
		png,
	};

	// Type by magic bytes, NEVER by extension. A .png that is not a PNG is
	// refused: an extension is attacker-chosen, and a browser told a file is an
	// image when it is markup is the whole of stored XSS.
	//
	// Only JPEG and PNG are uploadable. SVG remains servable — the existing
	// store holds logos — but not uploadable through the browser, because
	// stripping metadata from SVG means parsing untrusted XML, and an XML
	// sanitiser against a script vector is a well-known way to be almost right.
	// SVG that is already in the store is made inert by the CSP on every media
	// response instead.
	std::optional<image_kind> sniff(std::string_view bytes);

	// 8 MB. Above a full-resolution phone photograph, below the
	// max-request-size in wt_config.template.xml — so this refusal, which can
	// explain itself, is what a coach hits first rather than Wt's, which cannot.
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

	// Sniffs, then dispatches. The single entry point every caller outside this
	// file uses: a caller that picked the stripper itself would be a caller
	// deciding an image's type, and type is decided by magic bytes here and
	// nowhere else.
	strip_result strip_metadata(std::string_view input);
} // namespace media
