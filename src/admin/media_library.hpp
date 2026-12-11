#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "admin/media_worklist.hpp"
#include "media/asset.hpp"
#include "media/manifest_document.hpp"

namespace admin
{
	// /admin/media as a library (spec 2026-12-11-media-library-album-editor-
	// design.md, "The library"): every image in the image list, found by a
	// search, narrowed by a chip and sorted. Pure: what the screen
	// (media_library_view.cpp) shows is decided here, over values it read.

	// The chips, in their order: All, In albums, On pages, Robots & sponsors,
	// Not used.
	enum class library_chip
	{
		all,
		albums,
		pages,
		items,
		unused,
	};

	enum class library_sort
	{
		newest,
		oldest,
		key,
	};

	// What the library shows: one address each (library_path).
	struct library_view
	{
		library_chip chip{library_chip::all};
		library_sort sort{library_sort::newest};
		// How many pages of library_page_size are shown: "Show more" pressed
		// pages − 1 times.
		int         pages{1};
		std::string query;

		bool operator==(const library_view&) const = default;
	};

	inline constexpr std::size_t library_page_size = 60;

	// The chip's label, as its link shows it ("Robots & sponsors").
	std::string_view chip_label(library_chip chip);

	// /admin/media[/in/<albums|pages|items|unused>][/sort/<oldest|key>]
	// [/page/<n>][/find/<query>], each default left out; the query trimmed,
	// and last, because it is the rest of the path (it may hold '/').
	std::string library_path(const library_view& view);

	// What follows /admin/media, read back: nullopt for anything
	// library_path never writes (a default spelled out, segments out of
	// order, /page/1, an empty query).
	std::optional<library_view> library_view_from(std::string_view rest);

	// One image as the library shows it.
	struct library_image
	{
		asset_entry asset;
		// The file's modification time under media/: when it was uploaded,
		// adopted or published from the tray. The clock's minimum when it
		// cannot be read.
		std::filesystem::file_time_type added{std::filesystem::file_time_type::min()};
		// Every reference naming it, drafts and working copies included, in
		// `refs` order.
		std::vector<image_reference> uses;
		// Its captions in every album holding it.
		std::vector<std::string> captions;
		// Nothing names it: what the Unused worklist counts.
		bool unused{false};
		// What a search looks in, lower-cased once when the library is read
		// (library_images): its key, its file name, the words of each place
		// using it and its album captions. A keystroke reads only this.
		std::vector<std::string> searchable;
	};

	// Every image-list entry, with its uses (from `refs`, which
	// collect_image_references gives, drafts included), its album captions
	// and when its file was written. In `doc` order.
	std::vector<library_image> library_images(const media::manifest_document&     doc,
	                                          const std::vector<image_reference>& refs,
	                                          const std::filesystem::path&        media_dir);

	// Whether `image` is under `chip` and every word of `query` (any case)
	// is found in its `searchable` text: its key, its file name (the path's
	// last segment), the live words (alt text, credit) of any place using it
	// or any of its album captions. A blank query matches every image.
	bool library_matches(const library_image& image, library_chip chip, const std::string& query);

	// Newest first, oldest first or by key; ties by key.
	void library_sort_images(std::vector<library_image>& images, library_sort sort);

	// A tile's few words on where the image is used: "Not used", the first
	// use's label, or that and " · N more".
	std::string library_usage_line(const library_image& image);
} // namespace admin
