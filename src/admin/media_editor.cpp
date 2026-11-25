#include "media_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WFileUpload.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>

#include <algorithm>
#include <array>
#include <iterator>
#include <ranges>
#include <filesystem>
#include <functional>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_worklist.hpp"
#include "media/media_store.hpp"
#include "media/upload_guard.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scripted_slot.hpp"

namespace admin
{
	namespace
	{
		// Both of the "the file cannot be parsed at all" refusals — a reload
		// at the top of a mutation, and save()'s unreadable_on_disk — are the
		// same failure caught at two different moments, and both need the
		// same guidance: a reload will not fix this, the file itself needs a
		// hand repair. A coach seeing two different messages for the same
		// underlying problem would reasonably infer two different remedies.
		std::string hand_repair_message(const std::vector<std::string>& detail)
		{
			const auto joined = text::join(detail, " ");
			return "The manifest file on disk cannot be parsed at all, so nothing was saved. A reload will not "
			       "help — the file itself needs a hand repair before anything here can save again." +
			       (joined.empty() ? std::string{} : " " + joined);
		}

		// Three distinct refusals, three distinct next steps — collapsing
		// them into one string would leave a coach guessing which one
		// applies.
		std::string save_refusal_message(const media::save_result& result)
		{
			if(result.unreadable_on_disk)
			{
				return hand_repair_message(result.errors);
			}
			if(result.changed_on_disk)
			{
				return "The manifest changed on disk since this screen loaded it — someone edited it by hand, "
				       "or in another window. Nothing was saved. Reload this screen to see the current file "
				       "and make the change again.";
			}
			return "The change was refused: " + text::join(result.errors, " ");
		}

		constexpr std::string_view rescan_incomplete_message =
		  "Saved, but the site's own copy could not be refreshed, so it may not appear there until the server "
		  "is restarted.";

		enum class file_fate
		{
			none,    // the entry was already gone, so no file was known
			deleted, // removed, or already absent
			shared,  // kept: another remaining entry names it
			failed,  // the entry is gone and the file is still there
		};

		struct asset_deletion
		{
			// Empty on success. Set alongside `saved` when the manifest write
			// happened and something after it did not.
			std::string error;
			bool        saved{false};
			int         gallery_entries{0};
			file_fate   file{file_fate::none};
		};

		// delete_asset_and_file, with what the screen's confirmation needs to
		// say. Counted against the FRESHLY reloaded document rather than
		// whatever a screen was showing when it rendered — someone else may
		// have added or removed gallery entries for this asset since.
		asset_deletion delete_asset_entry(const render_context& ctx, const std::string& key)
		{
			asset_deletion outcome;

			auto loaded = ctx.manifest.load();
			if(!loaded.errors.empty())
			{
				outcome.error = hand_repair_message(loaded.errors);
				return outcome;
			}

			auto&      assets = loaded.document.assets;
			const auto entry  = std::ranges::find_if(assets, [&key](const asset_entry& a) { return a.key == key; });
			std::optional<std::string> named_path;
			if(entry != assets.end())
			{
				named_path = entry->path;
			}
			std::erase_if(assets, [&key](const asset_entry& a) { return a.key == key; });

			// A media item pointing at a deleted asset is the one shape
			// validate_manifest accepts and media_db::load_album then renders
			// as a gap — so the item goes with the asset, not left dangling.
			auto& items             = loaded.document.media_items;
			outcome.gallery_entries = static_cast<int>(
			  std::ranges::count_if(items, [&key](const media_item_entry& item) { return item.asset_key == key; }));
			std::erase_if(items, [&key](const media_item_entry& item) { return item.asset_key == key; });

			// A delete is idempotent even if the asset was already gone by the
			// time this reload ran: the erase above is a no-op, and the save
			// still runs so the confirmation reports what is really on disk.
			const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text);
			if(!result.ok)
			{
				outcome.error = save_refusal_message(result);
				return outcome;
			}
			outcome.saved = true;
			if(result.rescan_incomplete)
			{
				outcome.error = std::string{rescan_incomplete_message};
			}

			if(!named_path.has_value())
			{
				return outcome;
			}

			// THE MANIFEST FIRST, the file second. A failed delete here
			// leaves a file nothing names, which the dashboard lists — never
			// an entry naming nothing, which fails validation and disables
			// every takedown. For the same reason a file a remaining entry
			// still names is kept.
			if(media::path_named_by_other_entry(loaded.document, *named_path, key))
			{
				outcome.file = file_fate::shared;
				return outcome;
			}

			const auto file = media::store_file(ctx.media_dir, *named_path);
			std::error_code ec;
			if(file.has_value())
			{
				std::filesystem::remove(*file, ec);
			}

			// An unfinished upload interrupted after step 3 also has its
			// published copy in img/, which is served. It belonged to this key
			// alone (a re-upload's previous image, or this upload's own copy),
			// so it goes too — unless, again, another entry names it.
			if(file.has_value() && !ec && media::is_pending_path(*named_path))
			{
				const auto published_relative =
				  "img/" + named_path->substr(media::pending_dirname.size() + 1);
				if(!media::path_named_by_other_entry(loaded.document, published_relative, key))
				{
					std::filesystem::remove(ctx.media_dir / published_relative, ec);
				}
			}

			if(!file.has_value() || ec)
			{
				outcome.file = file_fate::failed;
				const auto failure = std::string{"The image was removed from the image list, but its file could "
				                                 "not be deleted. It is listed on the dashboard as an image file "
				                                 "that is not in the image list, and can be deleted from there."};
				outcome.error = outcome.error.empty() ? failure : outcome.error + " " + failure;
				return outcome;
			}
			outcome.file = file_fate::deleted;
			return outcome;
		}

		// accept_upload's rules, in its order, for any bytes about to be
		// listed — an upload's, or an unlisted file's being adopted — so the
		// two cannot drift. Every check runs before anything is written.
		struct checked_upload
		{
			std::string        error; // empty when the bytes may be listed
			std::string        key;   // trimmed
			std::string        alt_text;
			media::image_kind  kind{};
			media::strip_result stripped;
		};

		// The size and type rules alone: what decides whether a file could
		// EVER be listed, whatever key and alt text it is given.
		std::string content_refusal(std::uintmax_t size, std::string_view head)
		{
			if(size > media::max_upload_bytes)
			{
				return "That file is larger than 8 MB. Nothing was uploaded.";
			}
			if(!media::sniff(head).has_value())
			{
				return "That file is not a JPEG or a PNG. The name it was given does not decide this — the contents "
				       "do.";
			}
			return {};
		}

		checked_upload check_upload(const std::string& asset_key,
		                            const std::string& alt_text,
		                            const std::string& file_bytes)
		{
			checked_upload out;
			out.key = trim(asset_key);
			if(out.key.empty())
			{
				out.error = "Give the image a key — a short name like robot.tim.hero that the page content refers to.";
				return out;
			}

			// Before anything is read or written. An empty alt is refused at
			// startup by the scan, and requiring it here means the
			// accessibility gate is never the thing that discovers the
			// problem. Note that asset_entry::alt_text is NOT NULL and NOT
			// NULL accepts "", so the column is not this check.
			out.alt_text = trim(alt_text);
			if(out.alt_text.empty())
			{
				out.error = "Every image needs alt text — a sentence describing what is in it, for anyone who cannot "
				            "see it. An image without it is refused when the site starts.";
				return out;
			}

			if(out.error = content_refusal(file_bytes.size(), file_bytes); !out.error.empty())
			{
				return out;
			}
			out.kind = *media::sniff(file_bytes);

			// strip_metadata, never strip_jpeg or strip_png directly: it
			// sniffs again internally and dispatches, so type is decided by
			// magic bytes in exactly one place. It does not itself enforce
			// max_upload_bytes, which is why the size check above runs
			// first, before anything here is written.
			out.stripped = media::strip_metadata(file_bytes);
			if(!out.stripped.error.empty())
			{
				// The partial file is never written, so there is nothing to
				// remove.
				out.error = out.stripped.error;
			}
			return out;
		}

		class media_editor_screen: public admin_shell
		{
		public:
			explicit media_editor_screen(const render_context& ctx);

		private:
			void build();
			void build_upload_section();
			void build_upload_form(Wt::WContainerWidget* parent);
			void build_assets();
			void build_items();

			// Fires when WFileUpload finishes spooling the file — whether or
			// not the Upload button's own click called upload(), since with
			// JavaScript off the browser has already posted the whole form
			// by the time a click event reaches the server at all. Takes the
			// whole form_field, not just the control, so a refusal can mark
			// the field's own error element the same way save_asset does.
			void handle_uploaded(form_field key_field, form_field alt_field, Wt::WFileUpload* file_upload);

			void save_asset(const std::string& key);
			void delete_asset(const std::string& key);
			void save_item(const std::string& asset_key, Wt::WFormWidget* album_control,
			               Wt::WFormWidget* year_control, Wt::WFormWidget* ordinal_control);
			void delete_item(const std::string& asset_key);

			// Applies `mutate` to a fresh load of the manifest and saves the
			// result. Every mutation on this screen goes through here, so the
			// load-mutate-save-report sequence exists once.
			//
			// Reloading rather than editing a held copy is deliberate: the
			// writer refuses a save whose expected text does not match the
			// file, and a screen holding a document from five minutes ago would
			// refuse every save after someone else touched the file once.
			// Reloading means the conflict check catches a real concurrent
			// edit, not merely an old screen.
			//
			// `mutate` returns false when it found nothing to do — the row
			// being edited was removed by someone else between this screen's
			// render and this click — and is responsible for calling report()
			// itself before returning false, so the message names the actual
			// reason. `confirm` is a callable rather than a plain string
			// because it runs AFTER mutate, so a confirmation that depends on
			// something only the freshly reloaded document knows (how many
			// gallery entries a delete actually removed, say) reads real
			// numbers instead of ones this screen was showing when it
			// rendered.
			template<class Mutate, class Confirm>
			void apply(Mutate mutate, Confirm confirm);

			// report(hand_repair_message(detail)); see that function.
			void report_needs_hand_repair(const std::vector<std::string>& detail);

			// A COPY, never a reference: render_context is built on the stack
			// by the page controller for the duration of one render, exactly
			// as dashboard_screen's own m_content/m_media/etc. comment
			// explains — but accept_upload's declared signature takes the
			// whole bundle, and the upload button's handler fires long after
			// construction returns. Copying is safe where holding a
			// reference to the original struct would dangle: every member
			// inside the copy is either a reference bound to the same
			// session-scoped store the original pointed at, or a plain value
			// (media_dir, the callables) — nothing here is a reference to
			// the render_context struct's own now-gone stack storage.
			render_context m_ctx;

			media::manifest_writer& m_manifest;

			Wt::WContainerWidget* m_host{nullptr};

			// The document the controls were built from, so a save sends back
			// every field including the ones this screen does not edit.
			media::manifest_document m_document;
			std::vector<std::string> m_load_errors;

			// Keyed by asset key, because that is what the manifest keys on and
			// what a control's DOM id is built from.
			std::map<std::string, form_field> m_alt_fields;
			std::map<std::string, form_field> m_credit_fields;
			std::map<std::string, form_field> m_caption_fields;
		};

		media_editor_screen::media_editor_screen(const render_context& ctx):
		  admin_shell{screen::media, "Media"}, m_ctx{ctx}, m_manifest{ctx.manifest}
		{
			// Loaded ONCE, here, for the initial render. Every mutation below
			// goes through apply(), which reloads fresh rather than trusting
			// this snapshot — see apply()'s own comment.
			const auto loaded = ctx.manifest.load();
			m_document         = loaded.document;
			m_load_errors      = loaded.errors;

			// Outside m_host, which build() clears: a message about what just
			// happened must survive the rebuild it triggered.
			attach_status("media-editor-summary");
			// Unlike the error summary, add_live_region takes no id — nothing
			// before this screen needed to assert on a confirmation's exact
			// wording. This one does: the gallery-count regression test below
			// checks the number in the announced text, not just that some
			// text appeared.
			status().live()->setId("media-editor-live");

			m_host = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void media_editor_screen::report_needs_hand_repair(const std::vector<std::string>& detail)
		{
			report(hand_repair_message(detail));
		}

		void media_editor_screen::build()
		{
			m_host->clear();
			m_alt_fields.clear();
			m_credit_fields.clear();
			m_caption_fields.clear();

			if(!m_load_errors.empty())
			{
				// An empty list on a broken manifest reads as "the store is
				// empty", and a takedown processed in that state did not
				// apply — so this renders the error and NOTHING else. No
				// editing controls, no link onward.
				const auto joined = text::join(m_load_errors, " ");
				auto* const message =
				  add_paragraph(m_host, "The media manifest could not be read, so nothing here can be edited: " + joined);
				message->setId("media-load-error");
				return;
			}

			auto* const people_link = m_host->addNew<Wt::WAnchor>(
			  Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/media/people"});
			people_link->setId("media-people-link");
			set_plain_text(people_link, "Staff and alumni — the people on the site");

			// Beside it, because it answers the same question about the other
			// place person-identifying media lives: a photograph attached to
			// a task thread is as much a student's photograph as one in the
			// gallery, and until this screen existed there was no way to find
			// one. Its own paragraph, so the two links are not read as one.
			auto* const attachments_line = m_host->addNew<Wt::WContainerWidget>();
			attachments_line->setHtmlTagName("p");

			auto* const attachments_link = attachments_line->addNew<Wt::WAnchor>(
			  Wt::WLink{Wt::LinkType::InternalPath, std::string{paths::admin_path} + "/media/tasks"});
			attachments_link->setId("media-attachments-link");
			set_plain_text(attachments_link, "Task attachments — every file attached to the board");

			build_upload_section();
			build_assets();
			build_items();
		}

		void media_editor_screen::build_upload_section()
		{
			add_heading(m_host, "h2", "Add an image");

			add_paragraph(m_host,
			              "JPEG or PNG, up to 8 MB. The file is renamed after the key you give it, and every "
			              "camera detail it carries — location, date, camera serial number — is removed before it "
			              "is stored. Review every photograph of a student before uploading it.");

			// WFileUpload needs JavaScript to upload without a full page
			// submit, so uploading is the one thing on this screen that does
			// not work without it. A control that cannot work is worse than
			// none, so the slot shows the manual alternative to a visitor
			// without JavaScript and the form to one with it — never both,
			// and never the form to a browser that cannot use it.
			m_host->addNew<ui::scripted_slot>(
			  [this](Wt::WContainerWidget* const parent) { build_upload_form(parent); },
			  [](Wt::WContainerWidget* const parent)
			  {
				  add_paragraph(parent,
				                "Adding an image needs JavaScript, which is off in this browser. Everything else on "
				                "this screen works without it. Without JavaScript, add the image to media/img/ on the "
				                "server and add its entry to media/manifest.json by hand — but not immediately: the "
				                "site only re-reads the manifest when it restarts, or the next time something is saved "
				                "through this screen or the people screen, so a hand edit will not show up here until "
				                "one of those happens.")
				    ->setId("upload-nojs");
			  });
		}

		void media_editor_screen::build_upload_form(Wt::WContainerWidget* const parent)
		{
			auto* const form_host = parent->addNew<Wt::WContainerWidget>();
			form_host->setStyleClass("admin-form");

			auto key_field = add_form_field(form_host, "upload-key", "Key for the new image",
			                                std::make_unique<Wt::WLineEdit>(), true);
			auto alt_field = add_form_field(form_host, "upload-alt", "Alt text for the new image",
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
			// all: a visitor without JavaScript gets #upload-nojs instead.)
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
			// A block of its own with room beneath, so the caption is not flush
			// against the control (".field label" in _forms.scss never matched
			// this label, which IS the .field element).
			auto* const caption = file_group->addNew<Wt::WText>("Image file");
			caption->setStyleClass("field-caption");
			auto* const file_upload = file_group->addNew<Wt::WFileUpload>();
			file_upload->setId("upload-file");
			// Guides the file picker toward what sniff() actually accepts;
			// sniff() by magic bytes remains the real gate; this is a
			// convenience, not a security boundary a client controls.
			file_upload->setFilters("image/png,image/jpeg");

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
			Wt::WApplication::instance()->doJavaScript(
			  "(function(){"
			  "var container=" + file_group->jsRef() + ";"
			  "if(!container)return;"
			  "var patch=function(){"
			  "var e=document.getElementById('" + file_upload->id() + "');"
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

			auto* const submit = form_host->addNew<Wt::WPushButton>("Upload");
			submit->setId("upload-submit");
			submit->setStyleClass("button button-primary");

			// upload() only actually starts an asynchronous upload when
			// JavaScript is present (canUpload()); without it, the browser's
			// own form submit has already delivered the file by the time
			// this click event reaches the server, and upload() is a no-op.
			// Either way, uploaded() is what fires next — UNLESS the file is
			// larger than wt_config.template.xml's <max-request-size> (10
			// MB), in which case Wt aborts the request before uploaded() can
			// fire and emits fileTooLarge() instead. Leaving that signal
			// unconnected is exactly the silent-button failure this screen
			// exists to avoid: between accept_upload's own 8 MB cap and 10
			// MB, the coach gets that message; above 10 MB, without this
			// connection, nothing happens at all.
			submit->clicked().connect([file_upload] { file_upload->upload(); });
			file_upload->uploaded().connect([this, key_field, alt_field, file_upload]
			                                { handle_uploaded(key_field, alt_field, file_upload); });
			file_upload->fileTooLarge().connect(
			  [this](::int64_t)
			  { report("That file is larger than the server accepts (10 MB). Nothing was uploaded."); });
		}

		void media_editor_screen::handle_uploaded(form_field key_field, form_field alt_field,
		                                          Wt::WFileUpload* file_upload)
		{
			clear_field_error(alt_field);

			if(file_upload->empty())
			{
				report("No file was received. Nothing was uploaded.");
				return;
			}

			const auto key = key_field.control->valueText().toUTF8();
			const auto alt = alt_field.control->valueText().toUTF8();

			// Mirrors accept_upload's own empty-alt check, which stays
			// authoritative (it is what a caller that skips this widget
			// entirely goes through, and what the tests pin). This copy
			// exists so a refusal marks the SAME field save_asset marks on
			// the asset rows below — aria-describedby and all — rather than
			// landing only in the summary a screen-reader user would have to
			// go find.
			if(trim(alt).empty())
			{
				set_field_error(alt_field,
				                "Every image needs alt text — a sentence describing what is in it, for anyone who "
				                "cannot see it. An image without it is refused when the site starts.");
				report("The image was not uploaded: it needs alt text.");
				return;
			}

			// value_or(""): an unreadable spool file is indistinguishable from
			// an empty upload here, and accept_upload refuses both — its own
			// first check is on empty bytes.
			const auto bytes = text::read_file(file_upload->spoolFileName()).value_or(std::string{});
			const auto error = accept_upload(m_ctx, key, alt, bytes);
			if(!error.empty())
			{
				report(error);
				return;
			}

			// Through the file, exactly as apply() re-reads after every other
			// mutation on this screen: accept_upload already wrote the
			// manifest, so this reload is what makes the new asset appear in
			// the list below without a page refresh.
			const auto loaded = m_ctx.manifest.load();
			m_document         = loaded.document;
			m_load_errors      = loaded.errors;

			announce("Uploaded the image for " + trim(key) + ".");
			build();
		}

		void media_editor_screen::build_assets()
		{
			add_heading(m_host, "h2", "Assets");
			add_paragraph(m_host,
			              "Every image the site can show. Alt text is what a screen reader says in its place, and "
			              "it is required — an asset without it is refused when the site starts.");

			for(const auto& asset: m_document.assets)
			{
				const auto key = asset.key;

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form media-asset-row");

				add_heading(row, "h3", key);

				auto alt_field = add_form_field(row, "asset-alt-" + key, "Alt text for " + key,
				                                std::make_unique<Wt::WLineEdit>(), true);
				alt_field.control->setValueText(Wt::WString::fromUTF8(asset.alt_text));
				// add_form_field's own convention would id this
				// "asset-alt-<key>-error"; renamed to the "asset-alt-error-<key>"
				// selector the test and the e2e suite address, and the
				// describedby link moved with it so the two never drift apart.
				alt_field.error->setId("asset-alt-error-" + key);
				alt_field.control->setAttributeValue("aria-describedby", "asset-alt-error-" + key);

				auto credit_field = add_form_field(row, "asset-credit-" + key, "Credit for " + key,
				                                   std::make_unique<Wt::WLineEdit>(), false);
				credit_field.control->setValueText(Wt::WString::fromUTF8(asset.credit));

				m_alt_fields[key]    = alt_field;
				m_credit_fields[key] = credit_field;

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button = actions->addNew<Wt::WPushButton>("Save");
				save_button->setId("asset-save-" + key);
				save_button->setStyleClass("button button-primary");
				save_button->clicked().connect([this, key] { save_asset(key); });

				auto* const delete_button = actions->addNew<Wt::WPushButton>("Delete");
				delete_button->setId("asset-delete-" + key);
				delete_button->setStyleClass("button button-danger");
				delete_button->clicked().connect([this, key] { delete_asset(key); });
			}
		}

		void media_editor_screen::build_items()
		{
			add_heading(m_host, "h2", "Gallery entries");
			add_paragraph(m_host, "Each photo placed into an album, with the caption shown beside it.");

			for(const auto& item: m_document.media_items)
			{
				const auto asset_key = item.asset_key;

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form media-item-row");

				add_heading(row, "h3", asset_key);

				auto caption_field = add_form_field(row, "item-caption-" + asset_key, "Caption for " + asset_key,
				                                    std::make_unique<Wt::WLineEdit>(), false);
				caption_field.control->setValueText(Wt::WString::fromUTF8(item.caption));

				auto album_field = add_form_field(row, "item-album-" + asset_key, "Album for " + asset_key,
				                                  std::make_unique<Wt::WLineEdit>(), false);
				album_field.control->setValueText(Wt::WString::fromUTF8(item.album));

				auto year_field = add_form_field(row, "item-year-" + asset_key, "Year for " + asset_key,
				                                 std::make_unique<Wt::WLineEdit>(), false);
				year_field.control->setValueText(std::to_string(item.year));
				// type=number is a native input attribute, so the field still
				// constrains input with JavaScript off.
				year_field.control->setAttributeValue("type", "number");

				auto ordinal_field = add_form_field(row, "item-ordinal-" + asset_key, "Order for " + asset_key,
				                                    std::make_unique<Wt::WLineEdit>(), false);
				ordinal_field.control->setValueText(std::to_string(item.ordinal));
				ordinal_field.control->setAttributeValue("type", "number");

				m_caption_fields[asset_key] = caption_field;

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button = actions->addNew<Wt::WPushButton>("Save");
				save_button->setId("item-save-" + asset_key);
				save_button->setStyleClass("button button-primary");
				// Album, year and ordinal have no error target, so they are
				// captured by pointer straight into the handler rather than
				// routed through a member map the way the alt/credit/caption
				// fields are — nothing else needs to find them later.
				auto* const album_control   = album_field.control;
				auto* const year_control    = year_field.control;
				auto* const ordinal_control = ordinal_field.control;
				save_button->clicked().connect(
				  [this, asset_key, album_control, year_control, ordinal_control]
				  { save_item(asset_key, album_control, year_control, ordinal_control); });

				auto* const delete_button = actions->addNew<Wt::WPushButton>("Delete");
				delete_button->setId("item-delete-" + asset_key);
				delete_button->setStyleClass("button button-danger");
				delete_button->clicked().connect([this, asset_key] { delete_item(asset_key); });
			}
		}

		void media_editor_screen::save_asset(const std::string& key)
		{
			const auto alt_it    = m_alt_fields.find(key);
			const auto credit_it = m_credit_fields.find(key);
			if(alt_it == m_alt_fields.end() || credit_it == m_credit_fields.end())
			{
				// Rebuilt underneath this click by another handler; nothing to
				// read from.
				return;
			}

			clear_field_error(alt_it->second);

			const auto alt = trim(alt_it->second.control->valueText().toUTF8());
			if(alt.empty())
			{
				set_field_error(alt_it->second,
				                "Every image needs alt text — a sentence describing what is in it, for anyone who "
				                "cannot see it. An image without it is refused when the site starts.");
				report("The image was not saved: it needs alt text.");
				return;
			}

			const auto credit = trim(credit_it->second.control->valueText().toUTF8());

			apply(
			  [this, key, alt, credit](media::manifest_document& document) -> bool
			  {
				  for(auto& a: document.assets)
				  {
					  if(a.key == key)
					  {
						  a.alt_text = alt;
						  a.credit   = credit;
						  return true;
					  }
				  }
				  // Someone else deleted this asset between this screen's
				  // render and this click. Saying so, honestly, rather than
				  // announcing a save that did not happen — the coach typed
				  // an edit for something that is no longer there to edit.
				  report("This image is no longer in the media store — someone else removed it while this screen "
				         "was open, and nothing was saved.");
				  return false;
			  },
			  [key] { return "Saved the alt text and credit for " + key + "."; });
		}

		void media_editor_screen::delete_asset(const std::string& key)
		{
			const auto outcome = delete_asset_entry(m_ctx, key);
			if(!outcome.saved)
			{
				// Nothing was written; the screen still shows what it did.
				report(outcome.error);
				return;
			}

			// The write happened, so the list must show the file as it now is
			// whether or not something after the write failed.
			const auto loaded = m_manifest.load();
			m_document        = loaded.document;
			if(!outcome.error.empty())
			{
				report(outcome.error);
			}
			else
			{
				std::string confirmation = "Deleted " + key + ", and the " + std::to_string(outcome.gallery_entries) +
				                           (outcome.gallery_entries == 1 ? " gallery entry" : " gallery entries") +
				                           " that used it.";
				if(outcome.file == file_fate::deleted)
				{
					confirmation += " Its image file was deleted too.";
				}
				else if(outcome.file == file_fate::shared)
				{
					confirmation += " Its image file was kept, because another image in the list still uses it.";
				}
				announce(confirmation);
			}
			build();
		}

		void media_editor_screen::save_item(const std::string& asset_key, Wt::WFormWidget* album_control,
		                                    Wt::WFormWidget* year_control, Wt::WFormWidget* ordinal_control)
		{
			const auto caption_it = m_caption_fields.find(asset_key);
			if(caption_it == m_caption_fields.end())
			{
				return;
			}

			const auto caption      = trim(caption_it->second.control->valueText().toUTF8());
			const auto album        = trim(album_control->valueText().toUTF8());
			// Read as raw text here, not parsed yet: parse_int's fallback has
			// to be the value actually on disk at save time, not the one
			// this screen rendered with, so parsing waits until the freshly
			// reloaded item is in hand inside the mutate lambda below.
			const auto year_text    = year_control->valueText().toUTF8();
			const auto ordinal_text = ordinal_control->valueText().toUTF8();

			apply(
			  [this, asset_key, caption, album, year_text, ordinal_text](media::manifest_document& document) -> bool
			  {
				  for(auto& item: document.media_items)
				  {
					  if(item.asset_key == asset_key)
					  {
						  item.caption = caption;
						  item.album   = album;
						  // A malformed number must leave the stored value
						  // alone, never silently zero it — and "the stored
						  // value" means THIS item, freshly reloaded, not
						  // whatever this screen was showing when it
						  // rendered.
						  item.year    = parse_int(year_text, item.year);
						  item.ordinal = parse_int(ordinal_text, item.ordinal);
						  return true;
					  }
				  }
				  // Someone else deleted this gallery entry between this
				  // screen's render and this click.
				  report("This gallery entry is no longer in the media store — someone else removed it while "
				         "this screen was open, and nothing was saved.");
				  return false;
			  },
			  [asset_key] { return "Saved the gallery entry for " + asset_key + "."; });
		}

		void media_editor_screen::delete_item(const std::string& asset_key)
		{
			apply(
			  [asset_key](media::manifest_document& document) -> bool
			  {
				  auto& items = document.media_items;
				  std::erase_if(items,
				                [&asset_key](const media_item_entry& item) { return item.asset_key == asset_key; });
				  // Idempotent, same as delete_asset: an entry already gone by
				  // the time this reload ran is not a dishonest "delete", it
				  // is simply already done.
				  return true;
			  },
			  [asset_key] { return "Deleted the gallery entry for " + asset_key + "."; });
		}

		template<class Mutate, class Confirm>
		void media_editor_screen::apply(Mutate mutate, Confirm confirm)
		{
			auto loaded = m_manifest.load();
			if(!loaded.errors.empty())
			{
				// The same failure save() can hit below (unreadable_on_disk),
				// just caught one call earlier: the file went bad sometime
				// between this screen's last render and this click. Same
				// message, because it is the same remedy — a reload will not
				// fix it either way.
				report_needs_hand_repair(loaded.errors);
				return;
			}

			if(!mutate(loaded.document))
			{
				// mutate() has already reported why, honestly — typically
				// that the row being edited is no longer there. Refresh from
				// what was just read so the screen matches reality (the
				// vanished row drops out of the rebuild) without writing
				// anything: there is nothing honest to save.
				m_document = std::move(loaded.document);
				build();
				return;
			}

			const auto result = m_manifest.save(loaded.document, loaded.on_disk_text);
			if(!result.ok)
			{
				report(save_refusal_message(result));
				return;
			}

			m_document = std::move(loaded.document);
			// The write itself succeeded either way — result.ok is true here
			// regardless of rescan_incomplete — but a rescan that came back
			// incomplete means the derived database (what the live site
			// actually reads) was not confirmed reconciled against what was
			// just written. The per-action confirmation (confirm()) claims
			// more than that, so it is replaced rather than shown alongside
			// a caveat: a coach reading "Saved the alt text..." right next
			// to "may not appear until restarted" would reasonably wonder
			// which one to believe. build() still runs — the write is real,
			// and this screen's own list re-reads the manifest file
			// directly, not the derived database, so it stays accurate.
			if(result.rescan_incomplete)
			{
				report(std::string{rescan_incomplete_message});
			}
			else
			{
				announce(confirm());
			}
			build();
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_media_editor(const render_context& ctx)
	{
		return std::make_unique<media_editor_screen>(ctx);
	}

	std::string accept_upload(const render_context& ctx, const std::string& asset_key, const std::string& alt_text,
	                          const std::string& file_bytes)
	{
		auto checked = check_upload(asset_key, alt_text, file_bytes);
		if(!checked.error.empty())
		{
			return checked.error;
		}
		const auto& key         = checked.key;
		const auto& description = checked.alt_text;
		const auto& stripped    = checked.stripped;

		const auto filename = media::filename_for(key, checked.kind);
		if(!filename.has_value())
		{
			// The key slugifies to nothing — empty or entirely punctuation.
			// filename_for refuses rather than hand back a bare ".png", which
			// would be a hidden file with no name on disk.
			return "That key does not produce a usable filename — it needs at least one letter or digit in it.";
		}
		// Where the file waits until its entry exists, and where it ends up.
		// Both are checked for a collision: a different key's unfinished
		// upload owns its pending/ name exactly as a finished one owns img/.
		const auto staged_relative    = std::string{media::pending_dirname} + "/" + *filename;
		const auto published_relative = std::string{"img/"} + *filename;
		const auto collision          = [&](const media::manifest_document& document) -> std::string
		{
			for(const auto& asset: document.assets)
			{
				if(asset.key != key && (asset.path == published_relative || asset.path == staged_relative))
				{
					return "The filename generated for \"" + key + "\" (" + published_relative +
					       ") is already used by \"" + asset.key + "\". Choose a different key.";
				}
			}
			return {};
		};

		{
			// A collision check against a FRESH load, before anything is
			// written. filename_for documents but cannot itself detect this:
			// two different asset keys can slugify to the same filename
			// ("robot.tim.hero" and "robot!tim@hero" both give
			// "robot-tim-hero.png"). Without this check, the second upload
			// would silently overwrite the first's file on disk, and the
			// first manifest entry would then render someone else's
			// photograph — on a site whose images are of students.
			const auto collision_check = ctx.manifest.load();
			if(!collision_check.errors.empty())
			{
				return "The media manifest could not be read, so the image was not added: " +
				       collision_check.errors.front();
			}
			if(auto refusal = collision(collision_check.document); !refusal.empty())
			{
				return refusal;
			}
		}

		const auto staged = ctx.media_dir / staged_relative;

		// A failure before the entry is saved removes the staged file — unless
		// an entry names it after all, which only a concurrent upload of the
		// same key can have done, and whose entry would then name nothing.
		const auto discard_staged = [&]
		{
			const auto now = ctx.manifest.load();
			if(!now.errors.empty() || media::path_named_by_other_entry(now.document, staged_relative, std::string{}))
			{
				return;
			}
			std::error_code ignored;
			std::filesystem::remove(staged, ignored);
		};

		std::error_code ec;
		std::filesystem::create_directories(staged.parent_path(), ec);
		if(ec)
		{
			return "Could not create the upload staging directory. Nothing was uploaded.";
		}

		{
			// STEP 1: THE FILE FIRST, in pending/, which nothing serves. A
			// manifest entry naming a file that does not exist fails
			// validation for the WHOLE document, which disables
			// reconciliation for every category — a broken manifest is a
			// silently disabled takedown. And img/ is served straight from
			// disk, so the file must not appear there until an entry names
			// it: see media_store.hpp for the five steps.
			//
			// Written to a temporary and RENAMED over pending/<file>, never
			// opened in place. Step 3 may publish by hard link, so an upload
			// left unfinished after it has pending/<file> and img/<file>
			// sharing one inode: truncating pending/<file> would rewrite the
			// public image ahead of its entry, and a failed write would leave
			// it half-written. A rename replaces the name and leaves that
			// inode alone.
			auto temporary = staged;
			temporary += ".uploading";
			const auto write_failed = [&]
			{
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return std::string{"Could not write the image file. Nothing was uploaded."};
			};
			{
				std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
				if(!out)
				{
					return write_failed();
				}
				out.write(stripped.bytes.data(), static_cast<std::streamsize>(stripped.bytes.size()));
				out.close();
				if(!out)
				{
					return write_failed();
				}
			}
			std::filesystem::rename(temporary, staged, ec);
			if(ec)
			{
				return write_failed();
			}
		}

		// Loaded FRESH, here, rather than reusing collision_check above: the
		// document handed to save() below must be the whole document as it
		// exists right now, staff and alumni and every other asset included
		// — media_editor_screen::apply() follows the same reload-immediately-
		// before-mutating shape for the same reason. Building a document from
		// only what this function itself knows about would silently delete
		// every person on the site.
		auto loaded = ctx.manifest.load();
		if(!loaded.errors.empty())
		{
			discard_staged();
			return "The media manifest could not be read, so the image was not added: " + loaded.errors.front();
		}

		auto& assets = loaded.document.assets;

		// The collision check runs again, here, against THIS freshly
		// reloaded document — the earlier check above ran against a
		// separate, earlier load(), so two sessions uploading different
		// keys that both slugify to the same filename could otherwise both
		// pass the first check before either writes. This second pass
		// narrows that window to the same one apply()'s own reload-then-
		// mutate already accepts as the residual risk for every other edit
		// on this screen; only manifest_writer::save() itself is mutex-
		// serialised, and the two files' bytes are still written outside
		// that lock.
		if(auto refusal = collision(loaded.document); !refusal.empty())
		{
			discard_staged();
			return refusal;
		}

		// Replace an existing entry with the same key rather than adding a
		// second: two assets with one key is a state validate_manifest
		// accepts and media_db::upsert_asset then resolves arbitrarily.
		const auto existing =
		  std::ranges::find_if(assets, [&key](const asset_entry& e) { return e.key == key; });

		asset_entry entry;
		entry.key      = key;
		entry.path     = staged_relative;
		entry.alt_text = description;
		if(existing != assets.end())
		{
			// Credit is not part of this form; a re-upload through this
			// screen must not silently blank out a photographer's credit
			// that was set through the asset row below.
			entry.credit = existing->credit;
			*existing    = entry;
		}
		else
		{
			assets.push_back(entry);
		}

		// STEP 2: the entry, naming pending/. Valid, because the file exists;
		// listed but not yet reachable.
		const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(!result.ok)
		{
			discard_staged();
			std::string joined = "The manifest was not updated, so the image was not added. ";
			for(const auto& error: result.errors)
			{
				joined += error + " ";
			}
			return joined;
		}

		// STEPS 3 to 5: publish to img/, flip the entry, remove the staged
		// copy — the same routine startup runs on an upload this one never
		// got to finish.
		if(auto unfinished = media::finish_pending_upload(ctx.manifest, ctx.media_dir, key); !unfinished.empty())
		{
			// Past the flip (step 5 or the rescan failed), the message stands
			// on its own. Before it, this is not a refusal either: the entry
			// exists and names the staged file, which is a valid manifest, and
			// the upload is finished at the next start.
			const auto now = ctx.manifest.load();
			const auto it  = std::ranges::find_if(now.document.assets, [&key](const asset_entry& e) { return e.key == key; });
			if(now.errors.empty() && it != now.document.assets.end() && !media::is_pending_path(it->path))
			{
				return unfinished;
			}
			return "The image was added to the image list, but is not on the site yet. " + unfinished +
			       " It will be finished when the site next starts.";
		}

		// No separate rescan_incomplete check for step 2's save: the flip in
		// step 4 rescans again, and finish_pending_upload returns "" only
		// when that later rescan completed, so the site matches now.
		return {};
	}

	std::string delete_asset_and_file(const render_context& ctx, const std::string& key)
	{
		return delete_asset_entry(ctx, key).error;
	}
	namespace
	{
		constexpr std::string_view unlisted_gone_message =
		  "That file is no longer there — someone else deleted or moved it since this page loaded. Nothing was "
		  "changed.";

		// What a review action needs to know about an unlisted file before it
		// touches it, from a fresh read of the manifest and the disk.
		struct unlisted_target
		{
			// Empty when the file may be acted on.
			std::string error;
			// Set alongside `error` when the row has been resolved by someone
			// else: the file is gone, or an entry names it now.
			bool gone{false};
			// The NAME the row shows, under media_dir — never its canonical
			// target — so a delete removes a symlink, not what it points at.
			std::filesystem::path   file;
			media::loaded_manifest loaded;
		};

		unlisted_target locate_unlisted(const render_context& ctx, const std::string& relative_path)
		{
			unlisted_target out;
			out.loaded = ctx.manifest.load();
			if(out.loaded.parse_failed)
			{
				out.error = "The image list (media/manifest.json) could not be read, so whether this file is in it "
				            "cannot be told. Nothing was changed.";
				return out;
			}

			// The one lexical rule first, then containment after every
			// symlink is resolved, against the directory the path names.
			if(!media::is_store_relative_path(relative_path))
			{
				out.error = "That file is not under img/ or pending/, so it cannot be changed from here. Nothing was "
				            "changed.";
				return out;
			}
			const std::string_view top = relative_path.starts_with("img/") ? "img" : media::pending_dirname;
			const auto             lexical = ctx.media_dir / relative_path;
			const auto             resolved = media::resolve_within(ctx.media_dir, top, relative_path);
			std::error_code        ec;
			if(!resolved.has_value())
			{
				const bool there = std::filesystem::exists(std::filesystem::symlink_status(lexical, ec));
				out.gone         = !there;
				out.error        = there ? "That file leads outside img/ and pending/ (it is a link to somewhere "
				                           "else), so it cannot be changed from here. Nothing was changed."
				                         : std::string{unlisted_gone_message};
				return out;
			}
			if(!std::filesystem::is_regular_file(*resolved, ec) || ec)
			{
				out.gone  = true;
				out.error = std::string{unlisted_gone_message};
				return out;
			}

			// Listed NOW, by spelling or as the same file.
			if(const auto key = media::entry_naming(out.loaded.document, ctx.media_dir, relative_path); key.has_value())
			{
				out.gone  = true;
				out.error = "That file is now in the image list, as \"" + *key +
				            "\" — someone else added it since this page loaded. Nothing was changed.";
				return out;
			}
			out.file = lexical;
			return out;
		}

		// A temporary an upload writes and renames (media_store.hpp's steps
		// 1 and 3): one that is still there is either in flight or left by a
		// crash. Either way it is no image of anyone's choosing to list.
		bool is_upload_temporary(const std::string& relative_path)
		{
			return media::is_pending_path(relative_path) &&
			       (relative_path.ends_with(".uploading") || relative_path.ends_with(".publishing"));
		}

		// adoption_refusal's rules, for a file locate_unlisted has accepted.
		std::string content_refusal_of(const std::string& relative_path, const std::filesystem::path& file)
		{
			if(is_upload_temporary(relative_path))
			{
				return "This is a temporary file an upload writes while it is in progress, or one a failed upload "
				       "left behind. It can only be deleted.";
			}
			std::error_code ec;
			const auto      size = std::filesystem::file_size(file, ec);
			std::ifstream   in{file, std::ios::binary};
			if(ec || !in)
			{
				return "That file could not be read, so it cannot be added to the image list.";
			}
			std::array<char, 8> head{};
			in.read(head.data(), static_cast<std::streamsize>(head.size()));
			return content_refusal(size, std::string_view{head.data(), static_cast<std::size_t>(in.gcount())});
		}

		std::optional<std::string> read_whole(const std::filesystem::path& file)
		{
			std::ifstream in{file, std::ios::binary};
			if(!in)
			{
				return std::nullopt;
			}
			std::string bytes{std::istreambuf_iterator<char>{in}, std::istreambuf_iterator<char>{}};
			if(in.bad())
			{
				return std::nullopt;
			}
			return bytes;
		}

		bool key_is_listed(const media::manifest_document& doc, const std::string& key)
		{
			return std::ranges::any_of(doc.assets, [&key](const asset_entry& a) { return a.key == key; });
		}

		std::string key_taken_message(const std::string& key)
		{
			return "The image list already has an image called \"" + key +
			       "\". Choose a different key, or remove that image first.";
		}
	} // namespace

	std::string delete_unlisted_file(const render_context& ctx, const std::string& relative_path)
	{
		const auto target = locate_unlisted(ctx, relative_path);
		if(!target.error.empty())
		{
			return target.error;
		}
		std::error_code ec;
		std::filesystem::remove(target.file, ec);
		if(ec)
		{
			return "That file could not be deleted. It is still on the server.";
		}
		return {};
	}

	std::string adoption_refusal(const render_context& ctx, const std::string& relative_path)
	{
		const auto target = locate_unlisted(ctx, relative_path);
		if(!target.error.empty())
		{
			return target.error;
		}
		return content_refusal_of(relative_path, target.file);
	}

	std::string adopt_unlisted_file(const render_context& ctx,
	                                const std::string&    relative_path,
	                                const std::string&    key,
	                                const std::string&    alt_text,
	                                const std::string&    credit)
	{
		const auto target = locate_unlisted(ctx, relative_path);
		if(!target.error.empty())
		{
			return target.error;
		}
		if(!target.loaded.errors.empty())
		{
			// It parsed, but the writer refuses every save until the errors
			// are fixed — so refuse before the file is rewritten.
			return "The image list has errors, so nothing can be added to it until they are fixed on the Media "
			       "screen. Nothing was changed.";
		}

		// Size and type by the bytes' first few, before the whole file is
		// read: an 8 GB file is refused without reading it.
		if(auto refusal = content_refusal_of(relative_path, target.file); !refusal.empty())
		{
			return refusal;
		}
		const auto bytes = read_whole(target.file);
		if(!bytes.has_value())
		{
			return "That file could not be read, so it cannot be added to the image list.";
		}
		auto checked = check_upload(key, alt_text, *bytes);
		if(!checked.error.empty())
		{
			return checked.error;
		}
		if(key_is_listed(target.loaded.document, checked.key))
		{
			return key_taken_message(checked.key);
		}

		// A pending/ file finishes into img/ under the same name, as an
		// upload's does — so that name must be free, listed or not:
		// publishing renames over whatever is there.
		const bool pending = media::is_pending_path(relative_path);
		if(pending)
		{
			// Only for a pending/ path: an img/ name shorter than "pending/"
			// would make this substr throw.
			const auto      published_relative = "img/" + relative_path.substr(media::pending_dirname.size() + 1);
			std::error_code ec;
			if(media::entry_naming(target.loaded.document, ctx.media_dir, published_relative).has_value() ||
			   std::filesystem::exists(std::filesystem::symlink_status(ctx.media_dir / published_relative, ec)))
			{
				return "A file called " + published_relative +
				       " is already in the image directory, so this one cannot be moved there. Review that file "
				       "first. Nothing was changed.";
			}
		}

		// The stripped bytes replace the file by rename, never by writing in
		// place: an img/ file is served from disk, and must never be read
		// half-written. The temporary is in pending/, which nothing serves,
		// as media_store's own publish step makes its temporary there.
		{
			const auto      staging = ctx.media_dir / media::pending_dirname;
			std::error_code ec;
			std::filesystem::create_directories(staging, ec);
			auto temporary = staging / target.file.filename();
			temporary += ".adopting";
			const auto failed = [&]
			{
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return std::string{"Could not rewrite the file without its metadata. Nothing was changed."};
			};
			if(ec)
			{
				return failed();
			}
			{
				std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
				out.write(checked.stripped.bytes.data(), static_cast<std::streamsize>(checked.stripped.bytes.size()));
				out.close();
				if(!out)
				{
					return failed();
				}
			}
			std::filesystem::rename(temporary, target.file, ec);
			if(ec)
			{
				return failed();
			}
		}

		// Loaded FRESH for the save, for accept_upload's reason: the document
		// saved must be the whole document as it is now. The key and the file
		// are checked again against it.
		auto loaded = ctx.manifest.load();
		if(!loaded.errors.empty())
		{
			return "The image list could not be read, so the file was not added to it. Its metadata has been "
			       "removed; it is otherwise as it was.";
		}
		if(key_is_listed(loaded.document, checked.key))
		{
			return key_taken_message(checked.key);
		}
		if(const auto named = media::entry_naming(loaded.document, ctx.media_dir, relative_path); named.has_value())
		{
			return "That file is now in the image list, as \"" + *named +
			       "\" — someone else added it since this page loaded.";
		}

		asset_entry entry;
		entry.key      = checked.key;
		entry.path     = relative_path;
		entry.alt_text = checked.alt_text;
		entry.credit   = trim(credit);
		loaded.document.assets.push_back(entry);

		const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(!result.ok)
		{
			return save_refusal_message(result);
		}

		if(pending)
		{
			// Steps 3 to 5 of an upload: the entry names pending/ now, which
			// is a valid manifest, and this moves it to img/.
			if(auto unfinished = media::finish_pending_upload(ctx.manifest, ctx.media_dir, checked.key);
			   !unfinished.empty())
			{
				return "The image was added to the image list, but is not on the site yet. " + unfinished +
				       " It will be finished when the site next starts.";
			}
			return {};
		}
		if(result.rescan_incomplete)
		{
			return std::string{rescan_incomplete_message};
		}
		return {};
	}

	std::string remove_unused_image(const render_context& ctx, const std::string& key)
	{
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			return hand_repair_message(loaded.errors);
		}
		if(!key_is_listed(loaded.document, key))
		{
			return "That image is no longer in the image list — someone else removed it since this page loaded. "
			       "Nothing was changed.";
		}
		for(const auto& use: collect_image_references(ctx.content, loaded.document))
		{
			if(use.key == key)
			{
				return "That image is now used (" + use.label +
				       ") — someone else chose it since this page loaded — so it was not removed.";
			}
		}
		return delete_asset_and_file(ctx, key);
	}

	bool is_still_unlisted(const render_context& ctx, const std::string& relative_path)
	{
		// Only a row someone else RESOLVED leaves its list: the file gone, or
		// an entry naming it now. A refusal that resolves nothing — a
		// manifest that will not parse, a link leading outside img/ — keeps
		// the row, which a reload would show again anyway.
		return !locate_unlisted(ctx, relative_path).gone;
	}

	bool is_still_unused(const render_context& ctx, const std::string& key)
	{
		const auto loaded = ctx.manifest.load();
		if(loaded.parse_failed)
		{
			// Whether it is still unused cannot be told, which is not the
			// same as someone else having dealt with it.
			return true;
		}
		if(!key_is_listed(loaded.document, key))
		{
			return false;
		}
		const auto refs = collect_image_references(ctx.content, loaded.document);
		return std::ranges::none_of(refs, [&key](const image_reference& r) { return r.key == key; });
	}
} // namespace admin
