#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <optional>
#include <string>

#include "media/image_source.hpp"
#include "media/place.hpp"

struct resolved_image
{
	bool        resolved{false};
	std::string src;
	std::string alt;
	int         width{0};
	int         height{0};
	// The image's smaller copy (media/small_copy.hpp), when the scan found it
	// on disk: its address and width, for a srcset. Empty otherwise.
	std::string small_src;
	int         small_width{0};
	// The key names an image, but the place has no words for it: not drawn,
	// and not a missing image either (nothing is logged).
	bool        undescribed{false};
};

// Look up an asset key, to be drawn with a place's words (media/place.hpp):
// an album photo's, a coach's or an alumnus's entry words, or a content
// place's from images.words_for. Assets live outside the build, so a key can
// legitimately be unresolved at runtime; that is reported rather than thrown,
// and the caller renders nothing. Resolved only when the key names an image
// AND the words are described(): `alt` is "" for Decorative, else the words'
// alt text. The image's own words are never read.
resolved_image resolve_image(image_source& images, const std::string& asset_key,
                             const std::optional<media::place_words>& words);

// An <img> when the key resolves and the place is described, otherwise
// nullptr: a public page shows only what is there, so a missing image is no
// frame and no announcement, and so is an undescribed place. Every caller
// skips a null. An unresolved key is written to stderr ("media: unresolved
// asset key '<key>'"), which the e2e suite fails on, and the admin "Missing"
// worklist is where the team sees the gap; an undescribed place logs nothing.
// Decorative draws alt="".
// For a preview, a key the draft's overlay resolves (a tray photo it places)
// is resolved, and is not logged; a key withheld from the viewer is its
// stand-in words whatever the place's words are.
std::unique_ptr<Wt::WWidget> make_asset_image(image_source& images, const std::string& asset_key,
                                              const std::optional<media::place_words>& words);

// make_asset_image, with what it resolved: the gallery draws the same <img>
// (or stand-in, or nothing) and then reads the image's size and smaller copy
// from `image` to frame it and offer a srcset. `image` is unresolved for a
// stand-in or nothing.
struct drawn_image
{
	std::unique_ptr<Wt::WWidget> widget;
	resolved_image               image;
};
drawn_image draw_asset_image(image_source& images, const std::string& asset_key,
                             const std::optional<media::place_words>& words);
