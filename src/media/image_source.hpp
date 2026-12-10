#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"
#include "media/asset.hpp"
#include "media/media_db.hpp"
#include "media/place.hpp"
#include "media/tray_db.hpp"

// Where a renderer's images come from. The public site reads the image list
// (live_images); a preview of a draft reads it through the draft's overlay
// (draft_images): its tray photos, the words written for each placement and
// its album changes. Every section renderer takes one, so a preview is drawn
// by the same code a visitor's page is.
//
// An image carries no words a renderer reads: the words belong to the place
// it is shown (media/place.hpp). A content place's (a section's image, a
// robot's main photo, a sponsor's logo) come from words_for; an album photo's,
// a coach's and an alumnus's are on their entries. make_asset_image takes the
// place's words and draws nothing for a place with none.
class image_source
{
public:
	virtual ~image_source() = default;

	virtual std::optional<asset_entry>    find_asset(const std::string& key)   = 0;
	virtual std::vector<media_item_entry> load_album(const std::string& album) = 0;
	// The address an <img> loads the asset from.
	virtual std::string url_for(const asset_entry& a) = 0;
	// The words a content place describes `image_key` with, the image the
	// renderer is about to draw there, or nullopt when it has none (an
	// undescribed place, never drawn publicly). Words written for another
	// image (the place's stored image_key, or a placement's key, differs:
	// a History revert, a re-point, a changed image) are none: they describe
	// a picture the place no longer shows. Pure, so a decorator cannot forget
	// to forward it.
	virtual std::optional<media::place_words> words_for(const media::place_key& place,
	                                                    const std::string&      image_key) = 0;

	// The section about to be rendered (render_section calls it), so a tray
	// photo a draft places in one section resolves there and nowhere else.
	// The live site ignores it.
	virtual void begin_section(long long /*section_id*/) {}

	// The image about to be drawn outside any section: a robot's hero
	// ("robot-hero") or a sponsor's logo ("sponsor-logo"), the placement
	// `where` its editor writes. Like begin_section, only a draft's overlay
	// reads it.
	virtual void begin_item(const std::string& /*where*/) {}

	// Words drawn in place of the image `key` names, for a viewer who may not
	// see it (withholding_images); nullopt to draw it as usual. A withheld
	// image is not missing: make_asset_image draws the words and logs nothing.
	virtual std::optional<std::string> withheld(const std::string& /*key*/) { return std::nullopt; }
};

// The image list as visitors see it: media_db, addressed under
// paths::media_prefix.
class live_images final: public image_source
{
public:
	explicit live_images(media_db& media);

	std::optional<asset_entry>    find_asset(const std::string& key) override;
	std::vector<media_item_entry> load_album(const std::string& album) override;
	std::string                   url_for(const asset_entry& a) override;
	// The image list's words for the place (media_db::find_place), when
	// they were written for `image_key`.
	std::optional<media::place_words> words_for(const media::place_key& place,
	                                            const std::string&      image_key) override;

private:
	media_db& m_media;
};

// A draft's images over `base` (drafts spec §3 Preview, §4):
//
// * A placement supplies a place's words (words_for), over the image list's,
//   only for the place it names: a section ("section:<id>", or
//   "section:new-<n>" for a new section's id -n), the drafted item's own
//   place (`item`: "robot-hero" for robot:<id>, "sponsor-logo" for
//   sponsor:<id>), or an album photo the draft adds ("album:<name>", on the
//   item load_album returns), and only when the placement's key is the
//   image drawn there. Any other place has the image list's words;
//   there is no fallback to another placement, and another sponsor showing
//   the same logo keeps its own.
// * A tray photo resolves only when the draft uses it — a placement or an
//   album change names it — and is addressed at /unlisted/tray/<file>, which
//   only a signed-in drafter, uploader or administrator is served. A tray key
//   the draft does not use is unresolved: a draft must place it to show it.
// * load_album is the base album less the draft's removals for it, then its
//   additions, numbered after the existing photos, with the change's caption.
//
// Everything else falls through to `base`. Holds references: it lives for one
// render.
class draft_images final: public image_source
{
public:
	// `item`: the place of the robot or sponsor this draft is of, whose
	// "robot-hero" or "sponsor-logo" placement it is; none for a page.
	draft_images(image_source& base, media::tray_db& tray, const admin::draft_payload& payload,
	             std::optional<media::place_key> item = std::nullopt);

	std::optional<asset_entry>        find_asset(const std::string& key) override;
	std::vector<media_item_entry>     load_album(const std::string& album) override;
	std::string                       url_for(const asset_entry& a) override;
	std::optional<media::place_words> words_for(const media::place_key& place,
	                                            const std::string&      image_key) override;
	void                              begin_section(long long section_id) override;
	// Sets the current place to `where` in place of a section: a renderer
	// calls it before a robot's hero or a sponsor's logo.
	void begin_item(const std::string& where) override;

private:
	const admin::placement* placement_for(const std::string& key) const;
	bool                    draft_uses(const std::string& key) const;

	image_source&                   m_base;
	media::tray_db&                 m_tray;
	const admin::draft_payload&     m_payload;
	std::optional<media::place_key> m_item_place;
	std::optional<long long>        m_section;
	// The item begin_item named, while no section or album has replaced it.
	std::optional<std::string> m_item;
	// The album load_album last returned within the current section or item.
	std::optional<std::string> m_album;
};

// `base` for a viewer who may see only the keys in `shown` (a drafter's
// preview, drafts spec anti-goals): any other key is withheld, drawn as
// `words` with no picture and no alt text, and its album rows lose their
// captions and words. Everything else is `base`'s, words_for included:
// make_asset_image asks withheld() first, so a withheld image's place words
// are never drawn. Holds a reference: it lives for one
// render.
class withholding_images final: public image_source
{
public:
	withholding_images(image_source& base, std::set<std::string> shown, std::string words);

	std::optional<asset_entry>        find_asset(const std::string& key) override;
	std::vector<media_item_entry>     load_album(const std::string& album) override;
	std::string                       url_for(const asset_entry& a) override;
	std::optional<media::place_words> words_for(const media::place_key& place,
	                                            const std::string&      image_key) override;
	void                              begin_section(long long section_id) override;
	void                              begin_item(const std::string& where) override;
	std::optional<std::string>        withheld(const std::string& key) override;

private:
	image_source&         m_base;
	std::set<std::string> m_shown;
	std::string           m_words;
};
