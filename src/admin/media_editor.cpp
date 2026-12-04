#include "media_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFileUpload.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <algorithm>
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

#include "admin/revocation.hpp"
#include "admin/admin_shell.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_worklist.hpp"
#include "admin/upload_form.hpp"
#include "media/image_shrink.hpp"
#include "media/media_store.hpp"
#include "media/upload_guard.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/form_field.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/page_link.hpp"

namespace admin
{
	namespace
	{
		// An asset's key as an element id the dirty-form helpers accept
		// (letters, digits, '_' and '-'). Keys may hold '.', and the one-to-one
		// rule keeps two keys from sharing a form: every other character, and
		// '_' itself, becomes '_' and its two hex digits.
		std::string form_id_part(const std::string& key)
		{
			static constexpr char hex[] = "0123456789abcdef";
			std::string           out;
			for(const unsigned char c: key)
			{
				if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')
				{
					out += static_cast<char>(c);
				}
				else
				{
					out += '_';
					out += hex[c >> 4];
					out += hex[c & 15];
				}
			}
			return out;
		}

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

			// From the load to the save: see manifest_writer::hold_writes.
			const auto held   = ctx.manifest.hold_writes();
			auto       loaded = ctx.manifest.load();
			if(!loaded.errors.empty())
			{
				outcome.error = hand_repair_message(loaded.errors);
				return outcome;
			}

			// A draft names it: publishing that draft would show nothing
			// where the image was (drafts spec §3, every worklist counts
			// drafts), so the image stays until the draft lets go of it.
			// Someone's unsaved copy holds it the same way, but only its owner
			// can let go, so the refusal says so without naming them.
			const auto draft_refs = collect_draft_references(ctx.drafts, ctx.content, ctx.tray);
			const bool copies     = copies_use(draft_refs, key);
			if(const auto drafts = drafts_using(draft_refs, key); !drafts.empty())
			{
				outcome.error = "That image is used by " + std::string{drafts.size() == 1 ? "a draft" : "drafts"} +
				                " (" + text::join(drafts, "; ") +
				                "), so it was not deleted. Take it out of the draft, or publish or discard the draft, "
				                "first." +
				                (copies ? " " + std::string{copies_use_sentence} : std::string{});
				return outcome;
			}
			if(copies)
			{
				outcome.error = "That image was not deleted. " + std::string{copies_use_sentence};
				return outcome;
			}

			// Counted before detach_asset removes them, for the confirmation.
			outcome.gallery_entries = static_cast<int>(std::ranges::count_if(
			  loaded.document.media_items, [&key](const media_item_entry& item) { return item.asset_key == key; }));
			const auto named_path = detach_asset(loaded.document, key);

			// A delete is idempotent even if the asset was already gone by the
			// time this reload ran: detach_asset above is a no-op, and the save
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
			outcome.file = remove_unnamed_file(ctx, loaded.document, *named_path, key);
			if(outcome.file == file_fate::failed)
			{
				const auto failure = std::string{"The image was removed from the image list, but its file could "
				                                 "not be deleted. It is listed on the dashboard as an image file "
				                                 "that is not in the image list, and can be deleted from there."};
				outcome.error = outcome.error.empty() ? failure : outcome.error + " " + failure;
			}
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
		//
		// `limit` is what may be received: max_received_bytes for an upload,
		// which is then resized and held to max_upload_bytes once stored, and
		// max_upload_bytes for a file already on disk.
		std::string content_refusal(std::uintmax_t size, std::string_view head,
		                            std::uintmax_t limit = media::max_upload_bytes)
		{
			if(size > limit)
			{
				return limit == media::max_upload_bytes ? "That file is larger than 8 MB. Nothing was uploaded."
				                                        : "That file is larger than 40 MB. Nothing was uploaded.";
			}
			if(!media::sniff(head).has_value())
			{
				return "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide this — the "
				       "contents do.";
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

			// The alt-free rules (size, type, strip, resize) are
			// media::prepare_upload's, shared with the photo tray.
			auto prepared = media::prepare_upload(file_bytes);
			if(!prepared.error.empty())
			{
				out.error = prepared.error;
				return out;
			}
			out.kind           = prepared.kind;
			out.stripped.bytes = std::move(prepared.bytes);
			out.stripped.notes = std::move(prepared.notes);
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
			// by the time a click event reaches the server at all. The rules
			// are upload_form.hpp's submit_upload, shared with the picker.
			void handle_uploaded(const upload_form& form);

			void save_asset(const std::string& key);
			void delete_asset(const std::string& key);
			// A row's Save and Delete…, or, once Delete… is pressed without
			// JavaScript, the question and its Cancel and Delete permanently in
			// their place (with JavaScript the question is the screen's popup,
			// m_confirm, with the same ids): a delete takes the entry, its
			// gallery entries and the file, with no undo, so one press never
			// does it (the dashboard's Remove asks too).
			void show_asset_actions(Wt::WContainerWidget* actions, std::string key, bool confirming);
			ui::confirmation delete_question(const std::string& key);
			void save_item(const std::string& asset_key, const std::string& original_album,
			               Wt::WFormWidget* album_control, Wt::WFormWidget* year_control,
			               Wt::WFormWidget* ordinal_control, const std::string& form_id);
			void delete_item(const std::string& asset_key, const std::string& album);
			// A gallery entry's Save and Delete, or, once Delete is pressed
			// without JavaScript, the question and its Cancel and Remove from
			// album in their place (with JavaScript the question is m_confirm,
			// with the same ids): the entry's caption, year and order go with
			// it, so one press never does it. The image stays listed.
			struct item_row
			{
				std::string      asset_key;
				std::string      album;
				std::string      suffix;
				std::string      form_id;
				Wt::WFormWidget* album_control{nullptr};
				Wt::WFormWidget* year_control{nullptr};
				Wt::WFormWidget* ordinal_control{nullptr};
			};
			void show_item_actions(Wt::WContainerWidget* actions, item_row row, bool confirming);
			ui::confirmation remove_item_question(const std::string& asset_key, const std::string& album,
			                                      const std::string& suffix);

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

			// The row form a Save is writing (set around save_asset's and
			// save_item's apply(), empty otherwise), and the one apply() hands
			// the rebuild after a successful write, whose Save reads "Saved ✓".
			std::string m_saving_form;
			std::string m_saved_form;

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
			// Every Delete…'s question, outside m_host: a <dialog> is built on
			// the full render, never in an Ajax update.
			ui::confirm_popup*    m_confirm{nullptr};
			// The "Assets" heading, rebuilt with m_host: where focus goes once
			// a deleted image's row has gone with its opener.
			Wt::WWidget*          m_assets_heading{nullptr};
			// "Gallery entries", the same for a removed gallery entry.
			Wt::WWidget*          m_items_heading{nullptr};

			// The document the controls were built from, so a save sends back
			// every field including the ones this screen does not edit.
			media::manifest_document m_document;
			std::vector<std::string> m_load_errors;

			// Keyed by asset key, because that is what the manifest keys on and
			// what a control's DOM id is built from.
			std::map<std::string, form_field> m_alt_fields;
			std::map<std::string, form_field> m_credit_fields;
			std::map<std::pair<std::string, std::string>, form_field> m_caption_fields;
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

			m_host    = body()->addNew<Wt::WContainerWidget>();
			m_confirm = body()->addNew<ui::confirm_popup>("media-confirm");
			build();
		}

		void media_editor_screen::report_needs_hand_repair(const std::vector<std::string>& detail)
		{
			report(hand_repair_message(detail));
		}

		void media_editor_screen::build()
		{
			m_host->clear();
			m_assets_heading = nullptr;
			m_items_heading  = nullptr;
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
			  ui::page_link(std::string{paths::admin_path} + "/media/people"));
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
			  ui::page_link(std::string{paths::admin_path} + "/media/tasks"));
			attachments_link->setId("media-attachments-link");
			set_plain_text(attachments_link, "Task attachments — every file attached to the board");

			build_upload_section();
			build_assets();
			build_items();
		}

		void media_editor_screen::build_upload_section()
		{
			add_heading(m_host, "h2", "Add an image");
			add_upload_rules(m_host);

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
			add_upload_form(
			  parent, "upload", [this](const upload_form& form) { handle_uploaded(form); },
			  [this](const std::string& message) { report(message); });
		}

		void media_editor_screen::handle_uploaded(const upload_form& form)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_ctx.session, "uploaded"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			std::vector<std::string> notes;
			const auto error = submit_upload(m_ctx, form, received_bytes(*form.file), existing_key::replace, &notes);
			if(!error.empty())
			{
				report(error);
				return;
			}

			// Through the file, exactly as apply() re-reads after every other
			// mutation on this screen: accept_upload already wrote the
			// manifest, so this reload is what makes the new asset appear in
			// the list below without a page refresh.
			const auto key    = trim(form.key.control->valueText().toUTF8());
			const auto loaded = m_ctx.manifest.load();
			m_document         = loaded.document;
			m_load_errors      = loaded.errors;

			const auto removed = notes_sentence(notes);
			announce("Uploaded the image for " + key + "." + (removed.empty() ? "" : " " + removed));
			build();
		}

		void media_editor_screen::build_assets()
		{
			m_assets_heading = add_heading(m_host, "h2", "Assets");
			m_assets_heading->setId("media-assets-heading");
			add_paragraph(m_host,
			              "Every image the site can show. Alt text is what a screen reader says in its place, and "
			              "it is required — an asset without it is refused when the site starts.");

			for(const auto& asset: m_document.assets)
			{
				const auto key = asset.key;

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form media-asset-row");
				ui::track_dirty(row, "asset-form-" + form_id_part(key));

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
				show_asset_actions(actions, key, false);
			}
		}

		// `key` by value, and each handler below copies what it captured before
		// calling: every one of them clears or rebuilds the container that
		// owns it, which destroys the lambda, captures and all, mid-call.
		void media_editor_screen::show_asset_actions(Wt::WContainerWidget* actions, std::string key, bool confirming)
		{
			actions->clear();
			if(!confirming)
			{
				auto* const save_button =
				  ui::add_button(actions, "Save", ui::button_kind::primary, "asset-save-" + key);
				const auto form_id = "asset-form-" + form_id_part(key);
				ui::follow_dirty(save_button, form_id, "Save", "media-editor-summary", m_saved_form == form_id);
				save_button->clicked().connect([this, key] { save_asset(key); });

				auto* const delete_button =
				  ui::add_button(actions, "Delete…", ui::button_kind::destructive, "asset-delete-" + key);
				delete_button->clicked().connect(
				  [this, actions, delete_button, key]
				  {
					  auto* const self = this;
					  if(Wt::WApplication::instance()->environment().ajax())
					  {
						  self->m_confirm->ask(self->delete_question(key), *delete_button);
						  return;
					  }
					  self->show_asset_actions(actions, key, true);
				  });
				return;
			}

			// Without JavaScript: the question in place of the buttons, as
			// the popup asks it, with the same ids.
			auto c      = delete_question(key);
			c.on_cancel = [this, actions, key]
			{
				auto* const self = this;
				self->show_asset_actions(actions, key, false);
			};
			const auto safe_id = c.id + "-safe";
			auto* const box    = ui::add_inline_confirmation(actions, std::move(c));
			if(auto* const safe = box->findById(safe_id))
			{
				safe->setFocus();
			}
		}

		ui::confirmation media_editor_screen::delete_question(const std::string& key)
		{
			return ui::confirmation{
			  .question     = "Delete \"" + key + "\" from the image list, with its gallery entries and its image file?",
			  .explanation  = "There is no undo.",
			  .safe_label   = "Cancel",
			  .action_label = "Delete permanently",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "asset-delete-confirm-" + key,
			  .must_type    = std::nullopt,
			  .on_confirm   = [this, key](const std::string&)
			  {
				  auto* const self = this;
				  const auto  k    = key;
				  self->delete_asset(k);
				  // The row is gone with its opener, or a refusal says why:
				  // focus goes there (a no-op without the popup open).
				  if(!self->m_confirm->is_open())
				  {
					  return;
				  }
				  if(self->status().summary() != nullptr && !self->status().summary()->isHidden())
				  {
					  self->m_confirm->return_focus_to(*self->status().summary());
				  }
				  else if(self->m_assets_heading != nullptr)
				  {
					  self->m_confirm->return_focus_to(*self->m_assets_heading);
				  }
			  },
			  .on_cancel = {},
			  .details   = {},
			};
		}

		void media_editor_screen::build_items()
		{
			m_items_heading = add_heading(m_host, "h2", "Gallery entries");
			m_items_heading->setId("media-items-heading");
			add_paragraph(m_host, "Each photo placed into an album, with the caption shown beside it.");

			std::set<std::string> suffixes;
			for(const auto& item: m_document.media_items)
			{
				const auto asset_key = item.asset_key;
				const auto album     = item.album;
				// An entry is identified by (asset_key, album): one photo can
				// sit in several albums, so the key alone would repeat DOM ids.
				// Slugs can still meet ("Outreach" and "outreach" are two
				// entries, one slug), and a repeated id has Wt hand both rows'
				// posted values to one widget, so a later row that meets an
				// earlier one is numbered.
				auto suffix = text::slugify(asset_key) + "--" + text::slugify(album);
				for(int n = 2; suffixes.contains(suffix); ++n)
				{
					suffix = text::slugify(asset_key) + "--" + text::slugify(album) + "-" + std::to_string(n);
				}
				suffixes.insert(suffix);

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form media-item-row");
				const auto form_id = "item-form-" + suffix;
				ui::track_dirty(row, form_id);

				add_heading(row, "h3", asset_key);

				auto caption_field = add_form_field(row, "item-caption-" + suffix, "Caption for " + asset_key,
				                                    std::make_unique<Wt::WLineEdit>(), false);
				caption_field.control->setValueText(Wt::WString::fromUTF8(item.caption));

				auto album_field = add_form_field(row, "item-album-" + suffix, "Album for " + asset_key,
				                                  std::make_unique<Wt::WLineEdit>(), false);
				album_field.control->setValueText(Wt::WString::fromUTF8(item.album));

				auto year_field = add_form_field(row, "item-year-" + suffix, "Year for " + asset_key,
				                                 std::make_unique<Wt::WLineEdit>(), false);
				year_field.control->setValueText(std::to_string(item.year));
				// type=number is a native input attribute, so the field still
				// constrains input with JavaScript off.
				year_field.control->setAttributeValue("type", "number");

				auto ordinal_field = add_form_field(row, "item-ordinal-" + suffix, "Order for " + asset_key,
				                                    std::make_unique<Wt::WLineEdit>(), false);
				ordinal_field.control->setValueText(std::to_string(item.ordinal));
				ordinal_field.control->setAttributeValue("type", "number");

				m_caption_fields[{asset_key, album}] = caption_field;

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				// Album, year and ordinal have no error target, so they are
				// captured by pointer straight into the Save handler rather
				// than routed through a member map the way the
				// alt/credit/caption fields are — nothing else needs to find
				// them later.
				show_item_actions(actions,
				                  item_row{.asset_key       = asset_key,
				                           .album           = album,
				                           .suffix          = suffix,
				                           .form_id         = form_id,
				                           .album_control   = album_field.control,
				                           .year_control    = year_field.control,
				                           .ordinal_control = ordinal_field.control},
				                  false);
			}
		}

		// `row` by value, and each handler below copies what it captured
		// before calling, as show_asset_actions does: each clears or rebuilds
		// the container that owns it.
		void media_editor_screen::show_item_actions(Wt::WContainerWidget* actions, item_row row, bool confirming)
		{
			actions->clear();
			if(!confirming)
			{
				auto* const save_button =
				  ui::add_button(actions, "Save", ui::button_kind::primary, "item-save-" + row.suffix);
				ui::follow_dirty(save_button, row.form_id, "Save", "media-editor-summary", m_saved_form == row.form_id);
				save_button->clicked().connect(
				  [this, row]
				  {
					  auto* const self = this;
					  const auto  r    = row;
					  self->save_item(r.asset_key, r.album, r.album_control, r.year_control, r.ordinal_control, r.form_id);
				  });

				auto* const delete_button =
				  ui::add_button(actions, "Delete…", ui::button_kind::destructive, "item-delete-" + row.suffix);
				delete_button->clicked().connect(
				  [this, actions, delete_button, row]
				  {
					  auto* const self = this;
					  const auto  r    = row;
					  if(Wt::WApplication::instance()->environment().ajax())
					  {
						  self->m_confirm->ask(self->remove_item_question(r.asset_key, r.album, r.suffix), *delete_button);
						  return;
					  }
					  self->show_item_actions(actions, r, true);
				  });
				return;
			}

			// Without JavaScript: the question in place of the buttons, as
			// the popup asks it, with the same ids.
			auto c      = remove_item_question(row.asset_key, row.album, row.suffix);
			c.on_cancel = [this, actions, row]
			{
				auto* const self = this;
				const auto  r    = row;
				self->show_item_actions(actions, r, false);
			};
			const auto safe_id = c.id + "-safe";
			auto* const box    = ui::add_inline_confirmation(actions, std::move(c));
			if(auto* const safe = box->findById(safe_id))
			{
				safe->setFocus();
			}
		}

		ui::confirmation media_editor_screen::remove_item_question(const std::string& asset_key, const std::string& album,
		                                                           const std::string& suffix)
		{
			return ui::confirmation{
			  .question     = "Remove \"" + asset_key + "\" from the album \"" + album + "\"?",
			  .explanation  = "Its caption, year and order in that album are removed with it. The image itself stays "
			                  "on the site's image list.",
			  .safe_label   = "Cancel",
			  .action_label = "Remove from album",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = "item-delete-confirm-" + suffix,
			  .must_type    = std::nullopt,
			  .on_confirm   = [this, asset_key, album](const std::string&)
			  {
				  auto* const self = this;
				  const auto  k    = asset_key;
				  const auto  a    = album;
				  self->delete_item(k, a);
				  // The row is gone with its opener, or a refusal says why:
				  // focus goes there (a no-op without the popup open).
				  if(!self->m_confirm->is_open())
				  {
					  return;
				  }
				  if(self->status().summary() != nullptr && !self->status().summary()->isHidden())
				  {
					  self->m_confirm->return_focus_to(*self->status().summary());
				  }
				  else if(self->m_items_heading != nullptr)
				  {
					  self->m_confirm->return_focus_to(*self->m_items_heading);
				  }
			  },
			  .on_cancel = {},
			  .details   = {},
			};
		}

		void media_editor_screen::save_asset(const std::string& key)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_ctx.session, "saved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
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

			m_saving_form = "asset-form-" + form_id_part(key);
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
			m_saving_form.clear();
		}

		void media_editor_screen::delete_asset(const std::string& key)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_ctx.session, "deleted"); !refusal.empty())
			{
				report(refusal);
				return;
			}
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

		void media_editor_screen::save_item(const std::string& asset_key, const std::string& original_album,
		                                    Wt::WFormWidget* album_control, Wt::WFormWidget* year_control,
		                                    Wt::WFormWidget* ordinal_control, const std::string& form_id)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_ctx.session, "saved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			const auto caption_it = m_caption_fields.find({asset_key, original_album});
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

			m_saving_form = form_id;
			apply(
			  [this, asset_key, original_album, caption, album, year_text, ordinal_text](
			    media::manifest_document& document) -> bool
			  {
				  for(auto& item: document.media_items)
				  {
					  if(item.asset_key == asset_key && item.album == original_album)
					  {
						  if(album != original_album)
						  {
							  for(const auto& other: document.media_items)
							  {
								  if(other.asset_key == asset_key && other.album == album)
								  {
									  report("That image is already in " + album + ".");
									  return false;
								  }
							  }
						  }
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
			m_saving_form.clear();
		}

		void media_editor_screen::delete_item(const std::string& asset_key, const std::string& album)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_ctx.users, m_ctx.session, m_ctx.on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_ctx.session, "removed"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			apply(
			  [asset_key, album](media::manifest_document& document) -> bool
			  {
				  auto& items = document.media_items;
				  std::erase_if(items,
				                [&asset_key, &album](const media_item_entry& item) { return item.asset_key == asset_key && item.album == album; });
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
			// From the load to the save: see manifest_writer::hold_writes.
			const auto held   = m_manifest.hold_writes();
			auto       loaded = m_manifest.load();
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
			m_saved_form = m_saving_form;
			build();
			m_saved_form.clear();
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_media_editor(const render_context& ctx)
	{
		return std::make_unique<media_editor_screen>(ctx);
	}

	namespace
	{
		// A key the tray holds is a drafter's photo waiting for a publish
		// (drafts spec §3-4). Listed under it by someone else, the publish
		// would take the drafter's placement for a re-description of that
		// image, and drafters would see an image that is not theirs.
		constexpr std::string_view tray_key_message =
		  "That key belongs to a photo in the tray. Choose another key.";
	} // namespace

	// accept_upload, with the strip's notes handed back through `notes`
	// whatever the outcome; accept_upload passes them on only on success.
	static std::string store_upload(const render_context&     ctx,
	                                const std::string&        asset_key,
	                                const std::string&        alt_text,
	                                const std::string&        file_bytes,
	                                existing_key              on_existing,
	                                std::vector<std::string>& notes)
	{
		auto checked = check_upload(asset_key, alt_text, file_bytes);
		if(!checked.error.empty())
		{
			return checked.error;
		}
		notes = checked.stripped.notes;
		if(ctx.tray.find_by_key(checked.key).has_value())
		{
			return std::string{tray_key_message};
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
		// A file already on disk under either name that NO entry names: an
		// unlisted file (provisioned by hand, or waiting under Unlisted to be
		// adopted) or a stray staged one. Publishing renames over img/<file>
		// and staging over pending/<file>, and an unlisted file is in no
		// manifest backup, so this upload would destroy it with no undo — the
		// case adopt_unlisted_file already refuses. A file an entry names is
		// collision()'s business (another key) or this key's own to replace.
		// `include_staged` is false once this upload has staged its own file.
		const auto unlisted_in_the_way = [&](const media::manifest_document& document,
		                                     bool                            include_staged) -> std::string
		{
			std::vector<std::string> names{published_relative};
			if(include_staged)
			{
				names.push_back(staged_relative);
			}
			for(const auto& relative: names)
			{
				std::error_code ec;
				const bool      on_disk = std::filesystem::exists(std::filesystem::symlink_status(ctx.media_dir / relative, ec));
				if(on_disk && !media::entry_naming(document, ctx.media_dir, relative).has_value())
				{
					return "A file called " + relative +
					       " is already in the image directory, and no image uses it. Review it under Unlisted "
					       "first, or choose a different key. Nothing was uploaded.";
				}
			}
			return {};
		};
		// The picker's Add tab adds; it never replaces (existing_key above).
		const auto key_refused = [&](const media::manifest_document& document)
		{
			return on_existing == existing_key::refuse &&
			       std::ranges::any_of(document.assets, [&key](const asset_entry& a) { return a.key == key; });
		};
		constexpr std::string_view key_refused_message =
		  "That key is already an image — choose it on the Choose tab, or use a different key.";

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
			if(auto refusal = unlisted_in_the_way(collision_check.document, true); !refusal.empty())
			{
				return refusal;
			}
			if(key_refused(collision_check.document))
			{
				return std::string{key_refused_message};
			}
		}

		const auto staged = ctx.media_dir / staged_relative;

		// A failure before the entry is saved removes the staged file — unless
		// an entry names it after all, which only a concurrent upload of the
		// same key can have done, and whose entry would then name nothing.
		const auto discard_staged = [&]
		{
			const auto now = ctx.manifest.load();
			if(!now.errors.empty() || media::path_named_by_other_entry(now.document, ctx.media_dir, staged_relative, std::string{}))
			{
				return;
			}
			std::error_code ignored;
			std::filesystem::remove(staged, ignored);
		};

		// Held from before the file is staged, through the save and the finish
		// below (see manifest_writer::hold_writes). Staging outside it let two
		// uploads under keys that slugify alike both pass the first check and
		// rename over each other's pending/<file>, so one published the
		// other's photo under its own key. Under it, the second waits for the
		// first to finish, then finds its entry in the check below and is
		// refused, its own staged file discarded.
		const auto held = ctx.manifest.hold_writes();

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
		// every person on the site. The writes are held (above).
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
		// pass the first check. With the writes held since before staging,
		// this pass sees every upload that finished first.
		if(auto refusal = collision(loaded.document); !refusal.empty())
		{
			discard_staged();
			return refusal;
		}
		// img/ only: pending/<file> is now this upload's own staged file.
		if(auto refusal = unlisted_in_the_way(loaded.document, false); !refusal.empty())
		{
			discard_staged();
			return refusal;
		}
		if(key_refused(loaded.document))
		{
			discard_staged();
			return std::string{key_refused_message};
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
		// The file a re-upload replaces. When its name is the new one's, the
		// publish step renames over it; when it is not, it is deleted below,
		// once the new entry is finished.
		std::optional<std::string> replaced_path;
		if(existing != assets.end())
		{
			// Credit is not part of this form; a re-upload through this
			// screen must not silently blank out a photographer's credit
			// that was set through the asset row below.
			entry.credit = existing->credit;
			if(existing->path != published_relative && existing->path != staged_relative)
			{
				replaced_path = existing->path;
			}
			*existing = entry;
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
		//
		// No separate rescan_incomplete check for step 2's save: the flip in
		// step 4 rescans again, and finish_pending_upload returns "" only
		// when that later rescan completed, so the site matches now.
		const auto unfinished = media::finish_pending_upload(ctx.manifest, ctx.media_dir, key);
		const auto now        = ctx.manifest.load();
		if(!unfinished.empty())
		{
			// Past the flip (step 5 or the rescan failed), the message stands
			// on its own. Before it, this is not a refusal either: the entry
			// exists and names the staged file, which is a valid manifest, and
			// the upload is finished at the next start. The replaced file is
			// kept until then, because the new one is not on the site yet.
			const auto it = std::ranges::find_if(now.document.assets, [&key](const asset_entry& e) { return e.key == key; });
			if(!now.errors.empty() || it == now.document.assets.end() || media::is_pending_path(it->path))
			{
				return "The image was added to the image list, but is not on the site yet. " + unfinished +
				       " It will be finished when the site next starts.";
			}
		}

		if(replaced_path.has_value())
		{
			// The previous file, under its old name: only now that the new
			// entry is finished, and only if no entry names it any more —
			// delete's order and delete's rule. Left behind, it would sit in
			// img/ unlisted and public at its old address.
			std::string replaced_error;
			if(!now.errors.empty())
			{
				replaced_error = "The new image is on the site, but its previous file was kept under its old name, "
				                 "because the image list could not be read to check that nothing else uses it.";
			}
			else if(remove_unnamed_file(ctx, now.document, *replaced_path, std::string{}) == file_fate::failed)
			{
				replaced_error = "The new image is on the site, but its previous file, under its old name, could not "
				                 "be deleted. It is listed on the dashboard as an image file that is not in the image "
				                 "list, and can be deleted from there.";
			}
			if(!replaced_error.empty())
			{
				return unfinished.empty() ? replaced_error : unfinished + " " + replaced_error;
			}
		}
		return unfinished;
	}

	std::string accept_upload(const render_context&     ctx,
	                          const std::string&        asset_key,
	                          const std::string&        alt_text,
	                          const std::string&        file_bytes,
	                          existing_key              on_existing,
	                          std::vector<std::string>* notes_out)
	{
		std::vector<std::string> notes;
		auto                     error = store_upload(ctx, asset_key, alt_text, file_bytes, on_existing, notes);
		if(error.empty() && notes_out != nullptr)
		{
			*notes_out = std::move(notes);
		}
		return error;
	}

	std::string notes_sentence(const std::vector<std::string>& notes)
	{
		if(notes.empty())
		{
			return {};
		}
		return "Removed from the SVG: " + text::join(notes, "; ") + ".";
	}

	std::string delete_asset_and_file(const render_context& ctx, const std::string& key)
	{
		return delete_asset_entry(ctx, key).error;
	}

	std::optional<std::string> detach_asset(media::manifest_document& doc, const std::string& key)
	{
		auto&                      assets = doc.assets;
		const auto                 entry  = std::ranges::find_if(assets, [&key](const asset_entry& a) { return a.key == key; });
		std::optional<std::string> named_path;
		if(entry != assets.end())
		{
			named_path = entry->path;
		}
		std::erase_if(assets, [&key](const asset_entry& a) { return a.key == key; });

		// A media item pointing at a deleted asset is the one shape
		// validate_manifest accepts and media_db::load_album then renders as
		// a gap — so the item goes with the asset, not left dangling.
		std::erase_if(doc.media_items, [&key](const media_item_entry& item) { return item.asset_key == key; });
		return named_path;
	}

	file_fate remove_unnamed_file(const render_context&           ctx,
	                              const media::manifest_document& doc,
	                              const std::string&              relative_path,
	                              const std::string&              except_key)
	{
		if(media::path_named_by_other_entry(doc, ctx.media_dir, relative_path, except_key))
		{
			return file_fate::shared;
		}

		const auto      file = media::store_file(ctx.media_dir, relative_path);
		std::error_code ec;
		if(file.has_value())
		{
			std::filesystem::remove(*file, ec);
		}
		if(file.has_value() && !ec && media::is_pending_path(relative_path))
		{
			const auto published_relative = "img/" + relative_path.substr(media::pending_dirname.size() + 1);
			if(!media::path_named_by_other_entry(doc, ctx.media_dir, published_relative, except_key))
			{
				std::filesystem::remove(ctx.media_dir / published_relative, ec);
			}
		}
		return !file.has_value() || ec ? file_fate::failed : file_fate::deleted;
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
		// 1 and 3), or one adopt_unlisted_file rewrites a file through: one
		// that is still there is either in flight or left by a crash. Either
		// way it is no image of anyone's choosing to list — adopted, it would
		// publish as img/<file>.adopting.
		bool is_upload_temporary(const std::string& relative_path)
		{
			return media::is_pending_path(relative_path) &&
			       (relative_path.ends_with(".uploading") || relative_path.ends_with(".publishing") ||
			        relative_path.ends_with(".adopting"));
		}

		// check_adoption's rules, for a file locate_unlisted has accepted.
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
			std::string head(media::sniff_prefix_bytes, '\0');
			in.read(head.data(), static_cast<std::streamsize>(head.size()));
			head.resize(static_cast<std::size_t>(in.gcount()));
			return content_refusal(size, head);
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
		// Held from the check to the remove, so what was checked unlisted is
		// what is deleted: an adopt (or an upload, or any CMS save) that
		// lists this file waits for the remove, or lands first and is seen
		// by the check. Without it, an adopt landing in between leaves an
		// entry naming a file this has just removed. See
		// manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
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

	adoption_check check_adoption(const render_context& ctx, const std::string& relative_path)
	{
		const auto target = locate_unlisted(ctx, relative_path);
		if(!target.error.empty())
		{
			return {.refusal = target.error, .only_delete = false, .gone = target.gone};
		}
		auto refusal = content_refusal_of(relative_path, target.file);
		const bool only_delete = !refusal.empty();
		return {.refusal = std::move(refusal), .only_delete = only_delete, .gone = false};
	}

	// adopt_unlisted_file, with the strip's notes handed back through
	// `notes` whatever the outcome, as store_upload does.
	static std::string adopt_file(const render_context&     ctx,
	                              const std::string&        relative_path,
	                              const std::string&        key,
	                              const std::string&        alt_text,
	                              const std::string&        credit,
	                              std::vector<std::string>& notes)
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
		notes = checked.stripped.notes;
		if(ctx.tray.find_by_key(checked.key).has_value())
		{
			return std::string{tray_key_message};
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
		// are checked again against it. Held from here to the save: see
		// manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
		auto       loaded = ctx.manifest.load();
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

	std::string adopt_unlisted_file(const render_context&     ctx,
	                                const std::string&        relative_path,
	                                const std::string&        key,
	                                const std::string&        alt_text,
	                                const std::string&        credit,
	                                std::vector<std::string>* notes_out)
	{
		std::vector<std::string> notes;
		auto                     error = adopt_file(ctx, relative_path, key, alt_text, credit, notes);
		if(error.empty() && notes_out != nullptr)
		{
			*notes_out = std::move(notes);
		}
		return error;
	}

	std::string remove_unused_image(const render_context& ctx, const std::string& key)
	{
		// Across the checks and the delete, so what was checked is what is
		// deleted from: see manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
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
		for(const auto& use: collect_image_references(ctx, loaded.document))
		{
			// A copy taken since is delete_asset_and_file's to refuse, in
			// the words that name nobody.
			if(use.key == key && !use.unsaved_copy)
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
		const auto refs = collect_image_references(ctx, loaded.document);
		return std::ranges::none_of(refs, [&key](const image_reference& r) { return r.key == key; });
	}

	std::string add_gallery_entry(const render_context& ctx,
	                              const std::string&    key,
	                              const std::string&    album,
	                              const std::string&    caption,
	                              int                   year)
	{
		const auto named = std::string{trim(album)};
		if(named.empty())
		{
			return "Name the album first";
		}

		// A fresh load, never what the page editor showed when it rendered:
		// the save below is compare-and-set against exactly this text, and
		// held to it: see manifest_writer::hold_writes.
		const auto held   = ctx.manifest.hold_writes();
		auto       loaded = ctx.manifest.load();
		if(!loaded.errors.empty())
		{
			return hand_repair_message(loaded.errors);
		}
		if(!key_is_listed(loaded.document, key))
		{
			return "The image list has no image called \"" + key +
			       "\" — someone else may have removed it since this popup opened — so nothing was added to the "
			       "album.";
		}

		// An entry is identified by (asset_key, album), the pair
		// validate_manifest refuses a duplicate of and /admin/media's rows
		// are keyed on.
		int highest = 0;
		for(const auto& item: loaded.document.media_items)
		{
			if(item.album != named)
			{
				continue;
			}
			if(item.asset_key == key)
			{
				return "That image is already in this album.";
			}
			highest = std::max(highest, item.ordinal);
		}

		media_item_entry entry;
		entry.asset_key = key;
		entry.album     = named;
		entry.caption   = caption;
		entry.year      = year;
		entry.ordinal   = highest + 1;
		loaded.document.media_items.push_back(std::move(entry));

		const auto result = ctx.manifest.save(loaded.document, loaded.on_disk_text);
		if(!result.ok)
		{
			return save_refusal_message(result);
		}
		if(result.rescan_incomplete)
		{
			return std::string{rescan_incomplete_message};
		}
		return {};
	}
} // namespace admin
