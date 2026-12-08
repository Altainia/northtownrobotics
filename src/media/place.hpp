#pragma once

#include <charconv>
#include <optional>
#include <string>
#include <string_view>

#include "text.hpp"

// A place an image is shown, and the words it is described by there.
//
// Alt text says what a picture is meant to convey where it is shown, so one
// photo may need different words in two places. The words therefore belong
// to the place, never to the image. They are tier 2, like every caption and
// name: they live only in media/manifest.json and its media_db mirror, never
// in content/*.json, --export-content or History.
//
// Album photos, coaches and alumni are manifest entries already, so their
// words go on those entries (media_item_entry::words and the rest). A content
// place (a page section's own image, a robot's main photo, a sponsor's logo)
// has no manifest entry of its own, so it is keyed here by the content row's
// id, which a change of title, slug or words never alters.
//
// Header-only, and no Wt.
namespace media
{
	// What a place says about its image. Described means non-blank alt text,
	// or Decorative (drawn with alt="" and asked for nothing); a place that is
	// neither is undescribed, which is never drawn publicly.
	struct place_words
	{
		std::string alt_text;
		std::string credit;
		bool        decorative{false};

		bool described() const
		{
			return decorative || !text::is_blank(alt_text);
		}

		// The words as they are stored: trimmed, and no alt text under
		// Decorative. The one spelling of it: admin::place_fields::get()
		// reads its fields through it, and a write handed words from
		// elsewhere (admin::add_gallery_entry) stores them through it.
		place_words normalized() const
		{
			return place_words{.alt_text   = decorative ? std::string{} : text::trim_copy(alt_text),
			                   .credit     = text::trim_copy(credit),
			                   .decorative = decorative};
		}

		bool operator==(const place_words&) const = default;
	};

	enum class place_kind
	{
		section,
		robot,
		sponsor,
	};

	struct place_key
	{
		place_kind kind{place_kind::section};
		long long  id{0};

		bool operator==(const place_key&) const  = default;
		auto operator<=>(const place_key&) const = default;
	};

	inline std::string_view kind_name(place_kind kind)
	{
		switch(kind)
		{
		case place_kind::section:
			return "section";
		case place_kind::robot:
			return "robot";
		case place_kind::sponsor:
			return "sponsor";
		}
		return "section";
	}

	// "section:12", "robot:3", "sponsor:7": the manifest's spelling, and
	// media_db's.
	inline std::string to_string(place_key key)
	{
		return std::string{kind_name(key.kind)} + ":" + std::to_string(key.id);
	}

	// The inverse of to_string, and nothing else: a known kind, one colon, and
	// a positive id in plain decimal digits with no sign, space or leading
	// zero, so every key that reads is written back byte for byte.
	inline std::optional<place_key> parse_place_key(std::string_view text)
	{
		const auto colon = text.find(':');
		if(colon == std::string_view::npos)
		{
			return std::nullopt;
		}
		const auto kind_text = text.substr(0, colon);
		const auto id_text   = text.substr(colon + 1);

		place_key key;
		if(kind_text == "section")
		{
			key.kind = place_kind::section;
		}
		else if(kind_text == "robot")
		{
			key.kind = place_kind::robot;
		}
		else if(kind_text == "sponsor")
		{
			key.kind = place_kind::sponsor;
		}
		else
		{
			return std::nullopt;
		}

		if(id_text.empty() || id_text.front() < '1' || id_text.front() > '9')
		{
			return std::nullopt;
		}
		const auto* const first = id_text.data();
		const auto* const last  = id_text.data() + id_text.size();
		const auto [end, error] = std::from_chars(first, last, key.id);
		if(error != std::errc{} || end != last)
		{
			return std::nullopt;
		}
		return key;
	}

	// A content place's words, as the manifest's "places" array holds them.
	// `image_key` is the image the words described when they were written: a
	// place whose content now names another image has words for a picture it
	// no longer shows.
	struct place_entry
	{
		place_key   key;
		std::string image_key;
		place_words words;

		bool operator==(const place_entry&) const = default;
	};
} // namespace media
