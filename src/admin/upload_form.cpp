#include "upload_form.hpp"

#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <memory>
#include <utility>

#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "build_version.hpp"
#include "media/image_shrink.hpp"
#include "media/request_limit.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/ui_text.hpp"
#include "widgets/upload_send.hpp"

namespace admin
{
	void add_upload_rules(Wt::WContainerWidget* const parent)
	{
		// The size the running server takes (media::stated_upload_limit_bytes),
		// never the shrinker's own 40 MB alone.
		add_paragraph(
		  parent,
		  "JPEG, PNG, WebP or SVG, up to " + media::request_limit_text(media::stated_upload_limit_bytes()) +
		    " (SVG up to 1 MB); large photos are resized to 2400 pixels. The file is renamed after the key you "
		    "give it, and every camera detail it carries — location, date, camera serial number — is "
		    "removed before it is stored. An SVG is rebuilt without script, editor details or anything "
		    "it would load from elsewhere. Review every photograph of a student before uploading it. Its "
		    "description is not written here but in each place it is shown.");
	}

	void hide_upload_iframe(Wt::WContainerWidget* const file_group, Wt::WFileUpload* const file_upload)
	{
		// Under Ajax, WFileUpload wraps a second element nobody is meant to
		// perceive: a hidden <iframe> that receives the multipart upload's
		// response (see WFileUpload.C's createDomElement — it is built
		// entirely inside the Wt library). Found as a real axe violation
		// ("Frames must have an accessible name") the first time
		// /admin/media was scanned populated — this screen was previously
		// absent from the sweep entirely, so nothing had ever rendered
		// this control under axe before.
		//
		// Wt exposes no signal or override point for "this widget's Ajax
		// markup just landed" — WFileUpload has no rendered()/loaded()
		// hook, and enableAjax() (where the iframe is actually built) is
		// a library-internal call the bootstrap upgrade makes on its own
		// schedule, not something application code is notified of. So a
		// one-shot doJavaScript() querySelector, issued here at
		// construction time, runs while this form is being built (only ever in
		// Ajax mode, or inside ui::scripted_slot's enableAjax()) — before the
		// iframe is in the DOM to be found — and silently finds nothing. (Measured, not assumed: the one-shot
		// version shipped first and the axe violation was still present
		// after it, unattached to the iframe on inspection.)
		//
		// A MutationObserver sidesteps the timing question by waiting
		// for the iframe to actually exist, however long that takes —
		// but the node it watches matters. WFileUpload's own root DOM
		// node is what the ajax upgrade REPLACES wholesale (an <input>
		// swapped for a <form>, see getDomChanges()'s replaceWith), so a
		// reference captured once via file_upload->jsRef() would end up
		// pointing at the detached, pre-upgrade <input> and would never
		// observe anything again. Observing file_group instead — the
		// stable <label> wrapper one level up, which the upgrade only
		// ever mutates a CHILD of rather than replacing itself — and
		// re-querying by id inside patch() rather than trusting a
		// cached reference is what makes this correct across that swap.
		// Disconnects itself once it has applied the attributes, so it
		// does not run for the rest of the session.
		//
		// aria-hidden plus tabindex="-1" rather than a title, because
		// the iframe carries no content a screen reader should ever
		// announce — the same treatment the contact form gives its
		// honeypot field.
		//
		// The WIDGET's doJavaScript, not the application's: the picker
		// builds this form inside an event, already under Ajax, and an
		// application-level script then ran before the <label> was in the
		// DOM, found no container, and returned — leaving the iframe
		// unnamed (an axe frame-title failure in the picker's Add tab). A
		// widget's script runs once the widget itself has been rendered.
		file_group->doJavaScript("(function(){"
		                         "var container=" +
		                         file_group->jsRef() +
		                         ";"
		                         "if(!container)return;"
		                         "var patch=function(){"
		                         "var e=document.getElementById('" +
		                         file_upload->id() +
		                         "');"
		                         // A description set on the control (a field's "?"
		                         // help) belongs on the real <input> inside the
		                         // <form> the upgrade puts in its place.
		                         "var i=e&&e.tagName!=='INPUT'&&e.querySelector&&e.querySelector('input[type=file]');"
		                         "var d=e&&e.getAttribute('aria-describedby');"
		                         "if(i&&d&&!i.getAttribute('aria-describedby'))i.setAttribute('aria-describedby',d);"
		                         "var f=e&&e.querySelector&&e.querySelector('iframe');"
		                         "if(!f)return false;"
		                         "f.setAttribute('aria-hidden','true');"
		                         "f.setAttribute('tabindex','-1');"
		                         "return true;"
		                         "};"
		                         "if(patch())return;"
		                         "var obs=new MutationObserver(function(){if(patch())obs.disconnect();});"
		                         "obs.observe(container,{childList:true,subtree:true});"
		                         "})();");
	}

	Wt::WContainerWidget* add_upload_preview(Wt::WContainerWidget* host, Wt::WContainerWidget* file_group,
	                                         const std::string& id_prefix)
	{
		// An empty polite live region the script fills, and the sentence it
		// shows when the browser cannot decode a file, rendered here so no copy
		// lives in the script. Outside the file's <label> so a preview's file
		// name does not become part of the control's accessible name.
		auto* const preview = host->addNew<Wt::WContainerWidget>();
		preview->setId(id_prefix + "-preview");
		preview->setStyleClass("upload-preview");
		preview->setAttributeValue("role", "status");
		preview->setAttributeValue("aria-live", "polite");
		preview->setAttributeValue("aria-atomic", "true");
		auto* const fallback =
		  ui::add_paragraph(host, "This file can't be previewed here; it's checked when you upload it.");
		fallback->setId(id_prefix + "-preview-fallback");
		// The hidden attribute, not setHidden(): Wt renders a hidden widget's
		// content lazily ("..." until it is shown), and the script reads this
		// text while it stays hidden.
		fallback->setAttributeValue("hidden", "hidden");
		if(auto* const app = Wt::WApplication::instance())
		{
			app->require("/js/upload_preview.js?v=" BUILD_VERSION);
		}
		file_group->doJavaScript("ntrUploadPreview.bind('" + file_group->id() + "','" + preview->id() + "');");
		return preview;
	}

	void clear_upload_preview(Wt::WContainerWidget* preview)
	{
		preview->doJavaScript("ntrUploadPreview.clear('" + preview->id() + "');");
	}

	upload_form add_upload_form(Wt::WContainerWidget* const parent, const std::string& id_prefix,
	                            std::function<void(const upload_form&)>            received,
	                            std::function<void(const std::string& message)>    refused,
	                            std::function<std::string(const std::string& key)> check_key)
	{
		upload_form out;
		auto* const form_host = parent->addNew<Wt::WContainerWidget>();
		form_host->setStyleClass("admin-form");

		out.key = add_form_field(form_host, id_prefix + "-key", "Key for the new image",
		                         std::make_unique<Wt::WLineEdit>(), true);

		// WFileUpload is a WWebWidget, not a WFormWidget, so it cannot go
		// through add_form_field's setBuddy() wiring. A for="upload-file"
		// pointing AT the control by id would not work either: under
		// Ajax, WFileUpload::domElementType() renders a <form> wrapping
		// the real <input type=file>, whose own DOM id becomes
		// "in" + id() rather than id() — so a for= pointing at "upload-
		// file" resolves to the <form>, which is not a labelable
		// element, and the input ends up with no accessible name at all
		// in the one rendering mode where uploading actually works.
		// (Non-Ajax mode would render a bare <input id="upload-file">,
		// where a for= would work, but this form is not built there at
		// all: a visitor without JavaScript gets #upload-nojs instead,
		// and the picker exists only for a scripted page.)
		//
		// Making this container ITSELF the <label> sidesteps the id
		// mismatch entirely: the association is implicit, by nesting,
		// and holds regardless of what element WFileUpload wraps its
		// <input> in. A <form> nested inside a <label> is not valid
		// HTML phrasing content, so a strict validator would flag this —
		// but axe and every screen reader resolve the implicit
		// label/control association correctly regardless, and that is
		// the trade this makes on purpose.
		auto* const file_group = form_host->addNew<Wt::WContainerWidget>();
		file_group->setHtmlTagName("label");
		file_group->setStyleClass("field");
		// Named at once: the scripts below capture its id (jsRef) when they are
		// queued, so a later setId() would leave them pointing at the old one.
		file_group->setId(id_prefix + "-file-group");
		// A block of its own with room beneath, so the caption is not flush
		// against the control (".field label" in _forms.scss never matched
		// this label, which IS the .field element).
		auto* const caption = file_group->addNew<Wt::WText>("Image file");
		caption->setStyleClass("field-caption");
		auto* const file_upload = file_group->addNew<Wt::WFileUpload>();
		file_upload->setId(id_prefix + "-file");
		// Guides the file picker toward what sniff() actually accepts;
		// sniff() by magic bytes remains the real gate; this is a
		// convenience, not a security boundary a client controls.
		file_upload->setFilters("image/png,image/jpeg,image/webp,image/svg+xml");

		hide_upload_iframe(file_group, file_upload);

		add_upload_preview(form_host, file_group, id_prefix);

		auto* const submit =
		  ui::add_button(ui::add_form_actions(form_host), "Upload", ui::button_kind::primary, id_prefix + "-submit");

		// upload() only actually starts an asynchronous upload when
		// JavaScript is present (canUpload()); without it, the browser's
		// own form submit has already delivered the file by the time
		// this click event reaches the server, and upload() is a no-op.
		// Either way, uploaded() is what fires next, UNLESS the file is
		// larger than the running server's max-request-size (as recorded
		// by media::set_max_request_bytes), in which case Wt aborts the
		// request before uploaded() can fire and emits fileTooLarge()
		// instead. Leaving that signal unconnected is exactly the
		// silent-button failure this screen exists to avoid: between
		// accept_upload's own 40 MB cap and the server's limit, the coach
		// gets that message; above it, without this connection, nothing
		// happens at all.
		//
		// While the file is on its way: a photo made smaller in the browser
		// first (the press waits for it), then the bar and its status.
		auto* const progress = form_host->addNew<ui::upload_progress>(id_prefix);
		progress->follow(file_upload);
		ui::shrink_before_upload(file_group, submit, progress);
		submit->clicked().connect([file_upload, progress, key = out.key, check_key = std::move(check_key)] {
			// The key first: a file sent under a key that will be refused is
			// a wait for nothing.
			if(check_key)
			{
				if(const auto refusal = check_key(key.control->valueText().toUTF8()); !refusal.empty())
				{
					set_field_error(key, refusal);
					key.control->setFocus();
					return;
				}
				clear_field_error(key);
			}
			progress->start();
			file_upload->upload();
		});
		out.file     = file_upload;
		out.submit   = submit;
		out.progress = progress;
		file_upload->uploaded().connect([out, received = std::move(received)] {
			out.progress->finish();
			received(out);
		});
		file_upload->fileTooLarge().connect([progress, refused = std::move(refused)](::int64_t) {
			progress->finish(false);
			refused(media::server_refused_sentence("uploaded"));
		});
		return out;
	}

	std::optional<std::string> received_bytes(const Wt::WFileUpload& file)
	{
		if(file.empty())
		{
			return std::nullopt;
		}
		// value_or(""): an unreadable spool file is indistinguishable from
		// an empty upload here, and accept_upload refuses both — its own
		// first check is on empty bytes.
		return text::read_file(file.spoolFileName()).value_or(std::string{});
	}

	std::string submit_upload(const render_context& ctx, const upload_form& form,
	                          const std::optional<std::string>& bytes, existing_key on_existing,
	                          std::vector<std::string>* notes_out)
	{
		if(!bytes.has_value())
		{
			return "No file was received. Nothing was uploaded.";
		}

		const auto key = form.key.control->valueText().toUTF8();
		return accept_upload(ctx, key, *bytes, on_existing, notes_out);
	}
} // namespace admin
