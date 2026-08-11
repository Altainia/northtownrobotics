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
	std::string filename_for(const std::string& asset_key, image_kind kind);
} // namespace media
