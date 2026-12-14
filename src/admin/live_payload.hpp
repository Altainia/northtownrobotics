#pragma once

#include <optional>

#include "admin/draft_payload.hpp"
#include "admin/entity_snapshot.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// The payload the editor builds over live when there is no draft (its
	// base): the live row as the editor reads it (page_draft_base's
	// live_sections, item_draft_base's live) in the snapshot form a draft
	// holds, each image place's live words as placements (with_live_words,
	// over page_image_places / item_image_places), and, which the editor's
	// base leaves out (it prunes a state equal to live), the live album of
	// every gallery the item shows as a state whose base and photos are both
	// that album (none when the image list cannot be read). nullopt for an
	// item that does not exist; an item never published still has its live
	// row (Not on site) and so a payload. Given `draft`, the payload it is
	// to be compared with (admin::compare), also the live album of every
	// album that draft's content shows (a gallery section's, a robot's slug),
	// so a gallery pointed at an existing album shows that album's photos.
	// Reads the content and the image list; throws what they throw.
	std::optional<draft_payload> live_payload(const render_context& ctx, entity_kind kind, long long id,
	                                          const draft_payload* draft = nullptr);
} // namespace admin
