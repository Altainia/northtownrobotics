#pragma once

#include <Wt/WContainerWidget.h>
#include <Wt/WFileUpload.h>
#include <Wt/WPushButton.h>

#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "admin/media_editor.hpp"
#include "widgets/form_field.hpp"
#include "widgets/render_context.hpp"
#include "widgets/upload_send.hpp"

namespace admin
{
	// The image upload form, shared by /admin/media's "Add an image" and the
	// image picker's Add tab (admin/image_picker.hpp): the same fields, the
	// same copy and the same accept_upload rules in both, because two copies
	// of an upload form are two places for the 8 MB and camera-details rules
	// to drift apart in. An image is uploaded with no words of its own: alt
	// text belongs to each place the image is shown, and is asked for there.
	//
	// Built only where JavaScript runs: WFileUpload needs it to upload without
	// a full page submit. /admin/media puts it in a ui::scripted_slot; the
	// picker is a dialog, which only a scripted page can open.

	struct upload_form
	{
		form_field       key;
		Wt::WFileUpload* file{nullptr};
		Wt::WPushButton* submit{nullptr};
		// Shown while the file is sent (ui::upload_progress).
		ui::upload_progress* progress{nullptr};
	};

	// Names the hidden <iframe> Wt builds inside a WFileUpload under Ajax
	// (aria-hidden, no tab stop), once it exists. `file_group` is the stable
	// wrapper around `file_upload` and must already have its id. Shared by
	// every upload control, which is why it is not inlined in one of them.
	void hide_upload_iframe(Wt::WContainerWidget* file_group, Wt::WFileUpload* file_upload);

	// The preview of the chosen files (resources/js/upload_preview.js), built
	// in `host` after the file control: an empty polite live region with DOM id
	// `<prefix>-preview` the script fills, one item per file, and the hidden
	// sentence it shows for a file the browser cannot decode. Bound to
	// `file_group`, the stable wrapper, which must already have its id. Only
	// where JavaScript runs. Returns the preview, for clear_upload_preview.
	Wt::WContainerWidget* add_upload_preview(Wt::WContainerWidget* host, Wt::WContainerWidget* file_group,
	                                         const std::string& id_prefix);

	// Empties a preview built by add_upload_preview: after its files were uploaded.
	void clear_upload_preview(Wt::WContainerWidget* preview);

	// What is accepted, and what is removed before anything is stored: the
	// paragraph above the form.
	void add_upload_rules(Wt::WContainerWidget* parent);

	// The key field, the file control and the Upload button,
	// with DOM ids `<prefix>-key`, `<prefix>-file` and
	// `<prefix>-submit`. `received` runs when the browser has delivered the
	// file — or nothing, which submit_upload refuses — and `refused` with a
	// whole sentence when the request was larger than the server accepts at
	// all, so that is never a button that silently does nothing.
	//
	// `check_key`, when given, is asked at Upload's press with the key as
	// typed, before anything is sent: a refusal is said on the Key field and
	// nothing is uploaded (upload_key_refusal, media_editor.hpp).
	upload_form add_upload_form(Wt::WContainerWidget* parent, const std::string& id_prefix,
	                            std::function<void(const upload_form&)>            received,
	                            std::function<void(const std::string& message)>    refused,
	                            std::function<std::string(const std::string& key)> check_key = {});

	// The bytes the browser delivered, or nullopt when it delivered no file.
	// An unreadable spool file reads as empty bytes, which accept_upload
	// refuses as its first check.
	std::optional<std::string> received_bytes(const Wt::WFileUpload& file);

	// A received upload: refuses no file, then hands the rest to
	// accept_upload. Returns the message
	// to report, empty on success. The key is not trimmed here: accept_upload
	// trims it and the caller's announcement should use admin::trim too.
	//
	// `on_existing` is accept_upload's: /admin/media replaces an image whose
	// key is already listed, and the picker (existing_key::refuse) does not.
	// So is `notes_out`: what the SVG cleaner removed, for the caller's
	// announcement (notes_sentence).
	std::string submit_upload(const render_context& ctx, const upload_form& form,
	                          const std::optional<std::string>& bytes,
	                          existing_key                      on_existing = existing_key::replace,
	                          std::vector<std::string>*         notes_out   = nullptr);
} // namespace admin
