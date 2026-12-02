#pragma once

#include <optional>
#include <set>
#include <string>
#include <vector>

#include "admin/draft_payload.hpp"
#include "media/asset.hpp"
#include "media/media_db.hpp"
#include "media/tray_db.hpp"

// Where a renderer's images come from. The public site reads the image list
// (live_images); a preview of a draft reads it through the draft's overlay
// (draft_images): its tray photos, the alt text written for each placement and
// its album changes. Every section renderer takes one, so a preview is drawn
// by the same code a visitor's page is.
class image_source
{
public:
	virtual ~image_source() = default;

	virtual std::optional<asset_entry>    find_asset(const std::string& key)   = 0;
	virtual std::vector<media_item_entry> load_album(const std::string& album) = 0;
	// The address an <img> loads the asset from.
	virtual std::string url_for(const asset_entry& a) = 0;

	// The section about to be rendered (render_section calls it), so a draft
	// that places one image in two sections with different alt text draws
	// each with its own. The live site has one alt text per image and ignores
	// it.
	virtual void begin_section(long long /*section_id*/)
	{}

	// Words drawn in place of the image `key` names, for a viewer who may not
	// see it (withholding_images); nullopt to draw it as usual. A withheld
	// image is not missing: make_asset_image draws the words and logs nothing.
	virtual std::optional<std::string> withheld(const std::string& /*key*/)
	{
		return std::nullopt;
	}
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

private:
	media_db& m_media;
};

// A draft's images over `base` (drafts spec §3 Preview, §4):
//
// * A placement supplies the alt text and credit, over the image list's for a
//   listed key, only where it was placed: the section being rendered
//   ("section:<id>", or "section:new-<n>" for a new section's id -n), or the
//   album that section's gallery loaded ("album:<name>"). Anywhere else the
//   image list's text stands; there is no fallback to another placement.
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
	draft_images(image_source& base, media::tray_db& tray, const admin::draft_payload& payload);

	std::optional<asset_entry>    find_asset(const std::string& key) override;
	std::vector<media_item_entry> load_album(const std::string& album) override;
	std::string                   url_for(const asset_entry& a) override;
	void                          begin_section(long long section_id) override;

private:
	const admin::placement* placement_for(const std::string& key) const;
	bool                    draft_uses(const std::string& key) const;

	image_source&               m_base;
	media::tray_db&             m_tray;
	const admin::draft_payload& m_payload;
	std::optional<long long>    m_section;
	// The album load_album last returned within the current section.
	std::optional<std::string>  m_album;
};

// `base` for a viewer who may see only the keys in `shown` (a drafter's
// preview, drafts spec anti-goals): any other key is withheld, drawn as
// `words` with no picture and no alt text, and its album rows lose their
// captions. Everything else is `base`'s. Holds a reference: it lives for one
// render.
class withholding_images final: public image_source
{
public:
	withholding_images(image_source& base, std::set<std::string> shown, std::string words);

	std::optional<asset_entry>    find_asset(const std::string& key) override;
	std::vector<media_item_entry> load_album(const std::string& album) override;
	std::string                   url_for(const asset_entry& a) override;
	void                          begin_section(long long section_id) override;
	std::optional<std::string>    withheld(const std::string& key) override;

private:
	image_source&         m_base;
	std::set<std::string> m_shown;
	std::string           m_words;
};
