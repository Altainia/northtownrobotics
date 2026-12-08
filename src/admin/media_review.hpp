#pragma once

#include <functional>
#include <string>

#include "media/asset.hpp"
#include "media/media_store.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// The dashboard's two review popups, each filled into a shared
	// ui::modal_dialog and opened:
	//
	//   * an image file no entry names: its picture, path, size and date, and
	//     Delete or Add to image list (a key; no words, which each place that
	//     shows it writes) — or
	//     only Delete, saying why, for a file the upload rules refuse;
	//   * an image nothing uses: its picture, key, file and "Used in" (each
	//     place that shows it with its own words, when one has since), and
	//     Remove.
	//
	// Every action asks first, in `confirm` (the dashboard's confirmation
	// popup, opened over the review, which stays as it is underneath), and
	// then calls the media_editor.hpp function that re-reads the manifest at
	// that moment. A
	// success closes the popup. A refusal stays in it, said through the
	// popup's own status_region; if the row was resolved by someone else
	// meanwhile (the file gone, or listed; the image removed, or used), the
	// popup says so and the row leaves the list when it closes. Nothing here
	// is recorded in the admin history: keys, words and filenames are
	// tier 2.
	//
	// `done` runs once, when the popup closes by any means: `resolved` is
	// true when the row no longer belongs on its list, and `announcement`
	// is what the dashboard's own status region should say (empty for a
	// Cancel or an Escape). It runs inside the dialog's close, so it may call
	// modal_dialog::return_focus_to for that close.
	using review_done = std::function<void(bool resolved, const std::string& announcement)>;

	void open_unlisted_review(ui::modal_dialog&          dialog,
	                          ui::confirm_popup&         confirm,
	                          const render_context&      ctx,
	                          const media::unlisted_file& file,
	                          review_done                done);

	void open_unused_review(ui::modal_dialog&     dialog,
	                        ui::confirm_popup&    confirm,
	                        const render_context& ctx,
	                        const asset_entry&    asset,
	                        review_done           done);
} // namespace admin
