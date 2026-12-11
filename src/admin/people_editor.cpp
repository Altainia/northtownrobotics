#include "people_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "admin/media_worklist.hpp"
#include "admin/placed_image_field.hpp"
#include "admin/revocation.hpp"
#include "media/media_store.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/form_field.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/status_region.hpp"

namespace admin
{
	namespace
	{
		// /admin/media/people. Follows media_editor_screen's load-mutate-save-
		// report-rebuild shape exactly (see apply() below), with the
		// differences tier 2 requires: rows addressed by an index rather than a
		// stable key the way media_editor's asset rows are (a name is
		// person-identifying and changes, so it cannot serve as the key an
		// asset's key does) — but an index alone is not safe to mutate against:
		// it can silently rebind to whoever now occupies that position after a
		// concurrent edit, even against the freshly reloaded document apply()
		// always mutates. Every write path below therefore also captures the
		// row's IDENTITY at render time — (name, role) for staff, (name,
		// grad_year) for alumni, the same pairs media_scanner.cpp already
		// treats as reconciliation identities. staff_identity_check()/
		// alumni_identity_check() below verify it, and refuse whenever it is
		// not UNIQUE as well as present — validate_manifest refuses a
		// duplicate (name, role) for staff but has no equivalent rule for
		// alumni. The staff uniqueness check below is therefore unreachable
		// through this screen in practice, not merely rare:
		// validate_manifest's duplicate-staff error makes load().errors
		// non-empty for a manifest already on disk with two matching staff
		// rows too, not only for a save attempting to write one, and build()
		// renders NO rows at all — staff or alumni — when load().errors is
		// non-empty (see build() below), so a click that would exercise
		// staff_identity_check()'s ambiguous branch
		// has no button to originate it from. It stays in the code as
		// defence in depth against that rule ever being relaxed, verified
		// by reading rather than by a test that cannot currently reach it.
		// A duplicate identity is not exotic for ALUMNI, though: Add
		// refuses one, but a row edited to match another's makes one, and so
		// does a hand edit of media/manifest.json that copies an existing row
		// — a half-edited copy IS a duplicate identity, if only for as long as
		// it takes to fix the copied field. See people_editor.hpp for why this is one of the rules the
		// header lists. This screen also has a takedown that purges every
		// manifest backup rather than saving one row, and no revision history
		// recorded on any path.
		// A person's photo place on their row: its fields, and the key and
		// words this screen last put in them (alt text per use). Words are
		// for the photo they were written for, so the fields follow the key:
		// the row's own words for its own photo, nothing for another, and
		// hidden for none. With JavaScript the key's changed() follows it at
		// once; without, the save does, for words still as drawn.
		struct photo_place
		{
			struct drawn_words
			{
				std::string        own_key;
				media::place_words own_words;
				std::string        key;
				media::place_words words;
			};

			place_fields                 fields;
			std::shared_ptr<drawn_words> drawn;
			// The key field: its data-drawn-key is the browser's copy of
			// drawn->key, kept in step so part_toggle.js empties the words
			// at the next key typed that differs from it.
			Wt::WFormWidget* key_control{nullptr};

			// The key the fields were last filled for, here and in the
			// browser's copy.
			void drawn_for(const std::string& key, media::place_words words) const
			{
				drawn->key   = key;
				drawn->words = std::move(words);
				key_control->setAttributeValue("data-drawn-key", Wt::WString::fromUTF8(key));
			}

			void follow(const std::string& key) const
			{
				const auto words = key == drawn->own_key ? drawn->own_words : media::place_words{};
				fields.set(words);
				fields.box->setHidden(key.empty());
				drawn_for(key, words);
			}
		};

		photo_place add_photo_place(Wt::WContainerWidget* row, const std::string& prefix, Wt::WFormWidget* key_control,
		                            const std::string& own_key, const media::place_words& own_words)
		{
			const auto  key = trim(own_key);
			photo_place place{.fields      = add_place_fields(row, prefix),
			                  .drawn       = std::make_shared<photo_place::drawn_words>(photo_place::drawn_words{
			                          .own_key = key, .own_words = own_words, .key = key, .words = own_words}),
			                  .key_control = key_control};
			place.fields.set(own_words);
			place.fields.box->setHidden(key.empty());
			// A key typed and left empties the words in the browser, before
			// the change is sent (part_toggle.js's data-key-clears), so
			// nothing this server sends back can overwrite words typed next.
			key_control->setAttributeValue(
			  "data-key-clears", Wt::WString::fromUTF8(prefix + "-alt " + prefix + "-credit " + prefix + "-decorative"));
			key_control->setAttributeValue("data-drawn-key", Wt::WString::fromUTF8(key));
			key_control->changed().connect(key_control, [place, key_control] {
				const auto now = trim(key_control->valueText().toUTF8());
				if(now == place.drawn->key)
				{
					return;
				}
				// A typed key and a pick agree: the
				// words go. A typed key's were emptied
				// by the browser before this was sent,
				// so emptying them again changes no
				// field and Wt sends the browser
				// nothing that could overwrite typing;
				// a pick's (no browser change) go here.
				place.follow(now);
			});
			return place;
		}

		// How a person form's ids and labels are spelled. A row: kind
		// "staff", index "0", row_label "staff row 1", so id("name") is
		// "staff-name-0", label("Name") "Name for staff row 1" and
		// photo_prefix() "staff-photo-0". The Add form: index and row_label
		// empty, so "staff-add-name", "Name" and "staff-add-photo".
		struct person_naming
		{
			std::string kind;
			std::string index;
			std::string row_label;

			[[nodiscard]] std::string id(std::string_view field) const
			{
				return index.empty() ? kind + "-add-" + std::string{field} : kind + "-" + std::string{field} + "-" + index;
			}

			[[nodiscard]] std::string label(std::string_view text) const
			{
				return row_label.empty() ? std::string{text} : std::string{text} + " for " + row_label;
			}

			[[nodiscard]] std::string photo_prefix() const { return id("photo"); }
		};

		// The controls one person's form holds, the row's and the Add
		// form's alike.
		struct staff_controls
		{
			form_field       name;
			Wt::WFormWidget* role{nullptr};
			Wt::WFormWidget* email{nullptr};
			// Null when the form asks no order (the Add form).
			Wt::WFormWidget* ordinal{nullptr};
			form_field       asset;
			photo_place      place;
		};

		struct alumni_controls
		{
			form_field name;
			// A form_field, for the Add form's refusal of a year that is not
			// one.
			form_field       year;
			Wt::WFormWidget* role{nullptr};
			Wt::WFormWidget* note{nullptr};
			form_field       asset;
			photo_place      place;
		};

		// Which section an Add is for.
		enum class person_kind
		{
			staff,
			alumni,
		};

		constexpr std::string_view kind_text(person_kind kind)
		{
			return kind == person_kind::staff ? "staff" : "alumni";
		}

		// Where an Add form is a page of its own, without JavaScript.
		std::string add_path(person_kind kind)
		{
			return "/admin/media/people/" + std::string{kind_text(kind)} + "/new";
		}

		// A new coach goes at the end of Staff: one above the highest order,
		// or 1 for an empty list.
		int next_staff_ordinal(const std::vector<staff_entry>& staff)
		{
			int highest = 0;
			for(const auto& person: staff)
			{
				highest = std::max(highest, person.ordinal);
			}
			return highest + 1;
		}

		// A new alumnus's place: before the first one who graduated earlier,
		// else last, so a list kept newest first stays so and a year left
		// blank (0) goes last.
		std::size_t alumni_insert_at(const std::vector<alumni_entry>& alumni, int grad_year)
		{
			for(std::size_t i = 0; i < alumni.size(); ++i)
			{
				if(alumni[i].grad_year < grad_year)
				{
					return i;
				}
			}
			return alumni.size();
		}

		// A graduation year as typed: blank is 0 (the public card then
		// prints no "Class of"), else a whole number from 1900 to 2100.
		std::optional<int> parse_grad_year(std::string_view text)
		{
			const auto typed = trim(text);
			// "0" too: a row with no year was drawn as 0 before it was drawn
			// blank.
			if(typed.empty() || typed == "0")
			{
				return 0;
			}
			if(typed.size() != 4 || !std::ranges::all_of(typed, [](char c) { return c >= '0' && c <= '9'; }))
			{
				return std::nullopt;
			}
			const auto year = parse_int(typed, 0);
			if(year < 1900 || year > 2100)
			{
				return std::nullopt;
			}
			return year;
		}

		std::string added_sentence(const std::string& name)
		{
			return "Added " + name + ". They are not on the site until you publish them.";
		}

		constexpr std::string_view staff_listed_sentence =
		  "Someone with this name and role is already listed under Staff.";
		constexpr std::string_view alumni_listed_sentence =
		  "Someone with this name and graduation year is already listed under Alumni.";
		constexpr std::string_view year_sentence = "Enter the graduation year as a number, like 2024.";

		class people_editor_screen: public admin_shell
		{
		public:
			people_editor_screen(const render_context& ctx, people_view view);

		private:
			void build();
			void build_staff();
			void build_alumni();

			// One person's fields, from Name through the photo's words: a
			// row's (with_order: its Order field) and the Add form's, so the
			// two ask the same questions. `form_id` is the form the picker
			// marks and the key's change re-checks.
			staff_controls  add_staff_fields(Wt::WContainerWidget* form, const person_naming& naming,
			                                 const staff_entry& person, const std::string& form_id, bool with_order);
			alumni_controls add_alumni_fields(Wt::WContainerWidget* form, const person_naming& naming,
			                                  const alumni_entry& person, const std::string& form_id);

			// identity_name/identity_role and identity_name/identity_grad_year
			// below are the row's identity captured at render time — see the
			// class-level comment and staff_identity_check()/
			// alumni_identity_check() above.
			// `replace_box` and `offered_key`: the row's "Also delete their
			// previous photo if you change it" box, and the saved photo key it
			// was offered for (null and empty when it was not offered).
			// The Add control at the end of a section: a button opening the
			// popup with JavaScript, a link to the section's Add page without.
			void add_add_control(person_kind kind);
			// The Add form for `kind` in `parent`: the row's fields (no
			// Order), Add, and Cancel in the popup or the way back on the
			// page. Answers the Name field, which an open focuses.
			Wt::WFormWidget* build_add_form(Wt::WContainerWidget* parent, person_kind kind, bool in_popup);
			// Fills the popup for `kind` afresh and opens it.
			void open_add(person_kind kind);

			// What an Add press came to. `refused`: a check before the write
			// (the name, the year, a duplicate, the photo's words, the
			// permission), said through the form's `say`, the typing kept.
			// `failed`: the write itself, said in the screen's summary.
			// `added`: the new person's row index in m_document.
			struct add_outcome
			{
				enum class result
				{
					refused,
					failed,
					added,
					signed_out,
				};
				result      what{result::refused};
				std::size_t index{0};
			};

			add_outcome add_staff(const staff_controls& c, const std::function<void(const std::string&)>& say);
			add_outcome add_alumni(const alumni_controls& c, const std::function<void(const std::string&)>& say);
			// After an Add: the popup closes onto the new row's Publish, or
			// onto the summary after a failed write; the page goes back to
			// the list, which says what was added.
			void after_add(person_kind kind, const add_outcome& outcome, const std::string& name, bool in_popup);

			void save_staff(std::size_t index, std::string identity_name, std::string identity_role,
			                form_field name_field, Wt::WFormWidget* role_control, Wt::WFormWidget* email_control,
			                Wt::WFormWidget* ordinal_control, Wt::WFormWidget* asset_control, photo_place place,
			                Wt::WCheckBox* replace_box, std::string offered_key);
			void set_staff_published(std::size_t index, std::string identity_name, std::string identity_role,
			                         bool published);
			// `with_photo` and `offered_key`: whether the row's "Also delete
			// their photo" box was ticked when the question was asked (the
			// question says so), and the photo key it was offered for when the
			// row was built (empty when it was not offered).
			void delete_staff(std::size_t index, std::string identity_name, std::string identity_role, bool with_photo,
			                  std::string offered_key);

			void save_alumni(std::size_t index, std::string identity_name, int identity_grad_year, form_field name_field,
			                 form_field year_field, Wt::WFormWidget* role_control, Wt::WFormWidget* note_control,
			                 Wt::WFormWidget* asset_control, photo_place place, Wt::WCheckBox* replace_box,
			                 std::string offered_key);
			void set_alumni_published(std::size_t index, std::string identity_name, int identity_grad_year,
			                          bool published);
			void delete_alumni(std::size_t index, std::string identity_name, int identity_grad_year, bool with_photo,
			                   std::string offered_key);

			// A row's Delete asks first: "Delete <name>?", in the screen's
			// confirmation popup with JavaScript, and in place of the row's
			// buttons without it (same ids: `<prefix>-delete-confirm-<i>`).
			// Nothing is removed until its Delete; `perform` gets whether the
			// photo box was ticked when the question was asked, since the
			// question said so. `staff` names the section whose heading takes
			// the focus once the row is gone.
			void ask_delete(Wt::WContainerWidget* row, Wt::WContainerWidget* actions, Wt::WPushButton* opener,
			                const std::string& confirm_id, const std::string& name, Wt::WCheckBox* photo_box, bool staff,
			                std::function<void(bool with_photo)> perform);

			// The same load-mutate-save-report sequence as
			// media_editor_screen::apply, with two additions: it reports
			// whether the save actually happened, and whether the save's own
			// rescan came back incomplete. delete_staff/delete_alumni need
			// `saved` to know it is safe to purge backups — purging before a
			// save that then failed would discard the rollback for a save
			// that never took, which is the worst outcome: the person is
			// still on the site AND the history that could have restored the
			// previous state is gone. They need `rescan_incomplete` for the
			// same reason: manifest_writer::save() can write successfully and
			// still have its OWN rescan come back not fully reconciled (see
			// save_result::rescan_incomplete) — purging in that case would be
			// just as premature, because "gone from the site" is not yet true.
			//
			// `mutate` returns false when it found nothing to do — the row
			// being edited was removed by someone else between this screen's
			// render and this click — and is responsible for calling
			// report() itself before returning false, so the message names
			// the actual reason.
			struct apply_outcome
			{
				bool saved{false};
				bool rescan_incomplete{false};
			};

			template<class Mutate, class Confirm>
			apply_outcome apply(Mutate mutate, Confirm confirm);

			// The id of the row form a Save is writing (set by save_staff and
			// save_alumni around their apply(), empty for every other write),
			// and the one apply() hands the rebuild after a successful write,
			// whose Save then reads "Saved ✓".
			std::string m_saving_form;
			std::string m_saved_form;

			// A person's photo on their row, before Save and Delete, when
			// nothing but this row names it: "Also delete their previous photo
			// if you change it" (acted on by Save) and "Also delete their
			// photo" (acted on by Delete), both ticked. The "used elsewhere"
			// sentence instead when something else names it; nothing when the
			// row has no photo or names an image that is not in the image
			// list. Decided against m_built_refs, as the screen is built; the
			// Save and Delete handlers check again, fresh. Both boxes are null
			// when they are not offered.
			//
			// `row_label` ("staff row 1") ends each checkbox's accessible name,
			// hidden, so a screen reader can tell one row's box from the next.
			struct photo_choice
			{
				Wt::WCheckBox* replace_box{nullptr};
				Wt::WCheckBox* delete_box{nullptr};
			};

			photo_choice add_photo_choice(Wt::WContainerWidget* row, const std::string& prefix,
			                              const std::string& index_text, const std::string& row_label,
			                              const std::string& asset_key);

			// What a takedown, or a Save that changed the photo, did with the
			// person's (previous) photo, filled inside apply()'s mutation on the
			// freshly loaded document.
			struct photo_takedown
			{
				// The detached entry's file, deleted after the save.
				std::optional<std::string> path;
				std::string                key;
				// The box was ticked, but the fresh check found another use.
				bool kept_in_use{false};
				// The box was ticked, and the only other use is a saved
				// draft's (drafts spec §3): the titles of those drafts' pages.
				std::vector<std::string> kept_for_drafts;
				// The box was ticked, but the person's photo is no longer the
				// one it was offered for (changed in another tab): the box
				// never said anything about the new one.
				bool kept_changed{false};
			};

			// Inside a delete's mutation, BEFORE the person is erased from
			// `document`, whose own row is the one use the check expects: the
			// re-check against the fresh document and the content as it is
			// now, and the entry's removal from that same document, so the
			// person and their photo leave in ONE save. Best-effort the way
			// remove_unused_image's check is: page sections, robots and
			// sponsors live in content_db, which no lock here spans.
			photo_takedown detach_person_photo(media::manifest_document& document, const std::string& key,
			                                   const std::string& offered_key);

			// Once a save has detached the photo `key`: out of every unsaved
			// copy too (draft_db::strip_key_from_unsaved), logged when it
			// could not be.
			void strip_from_copies(const std::string& key);

			// What both takedowns do once apply() has returned.
			void finish_takedown(const apply_outcome& outcome, const std::string& name, const photo_takedown& photo);

			// The confirmation a takedown announces, from what it did with the
			// photo.
			static std::string takedown_confirmation(const std::string& name, const photo_takedown& photo);

			// Inside a Save's mutation, on the freshly loaded row, BEFORE the
			// new key is written to it: the previous photo detached by
			// detach_person_photo's rules when the box was ticked and the key
			// is changing (to another key or to none). A Save that keeps the
			// key does nothing here, ticked or not.
			photo_takedown detach_previous_photo(media::manifest_document& document, const std::string& saved_key,
			                                     const std::string& new_key, bool with_photo,
			                                     const std::string& offered_key);

			// What a Save that changed the photo does once apply() has
			// returned: the previous photo's file, and a report when it could
			// not go. No backup purge — this is an edit, not a takedown, and the
			// backups keep the old entry as they do for any edit.
			void finish_photo_change(const apply_outcome& outcome, const photo_takedown& photo);

			// The confirmation a Save announces, from what it did with the
			// previous photo.
			static std::string photo_change_confirmation(const photo_takedown& photo);

			// The refusal for a Save whose ticked box would delete the
			// previous photo, by a session that may no longer delete: empty
			// when the Save may go ahead. A Save that deletes nothing is not
			// checked, the same as before this box existed.
			std::string photo_change_refusal(bool with_photo, const std::string& new_key,
			                                 const std::string& offered_key);

			// Same wording as media_editor_screen::report_needs_hand_repair.
			// Both screens hit the same underlying failure — the manifest
			// cannot be parsed at all — and a coach seeing two different
			// messages for one problem would reasonably infer two different
			// remedies.
			void report_needs_hand_repair(const std::vector<std::string>& detail);

			// A person's photo is described on their row (alt text per use),
			// or Decorative: the words the row's fields hold, for a row whose
			// photo key is `asset_key`, or nullopt after marking Alt text and
			// reporting why. A row with no photo keeps no words, and a photo
			// whose key names no image-list entry has nothing to describe, so
			// it is never refused (the Missing-descriptions worklist names it
			// once the image arrives). A key the fields have not followed (no
			// JavaScript) is followed first when the words are still as drawn,
			// so a changed photo never keeps the words of the one before; the
			// refusal then shows the fields empty, and whatever is typed or
			// ticked next is the person's own, the same words included.
			// `say` reports the refusal: the screen's summary for a row, the
			// popup's for the Add form.
			std::optional<media::place_words> photo_words(const photo_place& place, const std::string& asset_key,
			                                              const std::function<void(const std::string&)>& say);

			media::manifest_writer& m_manifest;
			auth::user_db&          m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. Both takedown handlers need it
			// because a press by an account that has since been REMOVED must
			// end the session rather than merely refuse — see revocation.hpp.
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			Wt::WContainerWidget* m_host{nullptr};

			// The document the controls were built from, for the initial
			// render and for what a failed mutation reverts to. Every
			// mutation still goes through apply(), which reloads fresh
			// rather than trusting this snapshot.
			media::manifest_document m_document;
			std::vector<std::string> m_load_errors;

			// A COPY of the context, for media_editor_screen's m_ctx reason:
			// the image picker's handlers fire long after the render that
			// built this screen has returned.
			render_context m_ctx;
			// One picker for every image-key field here, outside m_host,
			// which build() clears.
			ui::modal_dialog* m_picker{nullptr};
			// Every Delete's question, outside m_host too: a <dialog> is built
			// on the full render, never in an Ajax update.
			ui::confirm_popup* m_confirm{nullptr};
			// The two Add popups, outside m_host for the same reason, and the
			// summary of whichever is filled.
			ui::modal_dialog* m_staff_add_dialog{nullptr};
			ui::modal_dialog* m_alumni_add_dialog{nullptr};
			status_region     m_add_status;
			// The list, or one of the Add pages without JavaScript.
			people_view m_view{people_view::list};
			// render_context::carry_notice, for an Add page's way back.
			std::function<void(std::string, std::string)> m_carry_notice;
			// An answered in-place question (no JavaScript), kept until the
			// next one: its own button's click is what removed it.
			std::unique_ptr<Wt::WWidget> m_retired_question;
			// The two section headings, rebuilt with m_host: where focus goes
			// once a deleted person's row has gone with its opener.
			Wt::WWidget* m_staff_heading{nullptr};
			Wt::WWidget* m_alumni_heading{nullptr};
			// Counts build()s, so an answer can tell whether its outcome
			// rebuilt the rows (and with them its in-place question).
			unsigned m_build_serial{0};
			// Every image reference on the site as this screen was last built,
			// for add_photo_choice. Never what a delete acts on.
			std::vector<image_reference> m_built_refs;
		};

		// A row's identity, captured when a screen is built and checked again
		// before that row is mutated. Measured, not assumed, to matter: an
		// earlier version of this check compared only the FRESHLY RELOADED
		// document at the captured index, and was reproduced misdirecting a
		// delete onto the wrong alumni row when two rows shared (name,
		// grad_year) — validate_manifest has no duplicate rule for alumni (only
		// for staff), so two rows sharing an identity save and scan cleanly,
		// and the row that ends up sitting at the captured index after a
		// concurrent edit removes its duplicate neighbour matches the captured
		// identity by coincidence, not because it is the same row.
		//
		// So this checks identity in TWO documents, not one: `rendered` is
		// m_document, the snapshot this screen was actually built from (and
		// therefore what its buttons' captured identities came from); `fresh`
		// is what apply() just reloaded. The row at `index` in `fresh` must
		// carry the identity, AND the identity must be unique in `rendered`
		// (this screen never had grounds to tell two on-screen rows sharing an
		// identity apart, independent of anything that happens afterward), AND
		// the identity must be unique in `fresh` (a duplicate introduced or
		// left behind by a concurrent edit is exactly as unsafe to bind to as
		// one that was already there). Any of those failing refuses — but NOT
		// with one message for all of them: an out-of-range index or a changed
		// row (identity_check::mismatch, below) really is "someone else changed
		// the manifest while this screen was open", and a reload shows the
		// current state. An ambiguous identity (identity_check::ambiguous) is a
		// different failure that message would misdescribe — nobody's edit
		// moved anything, two rows have shared this identity all along, and no
		// reload fixes that, only a hand edit giving them different names or
		// years. Unlike media_editor's key-addressed rows, an index cannot tell
		// an already-deleted row apart from a different row that now sits where
		// this one used to, which is why out-of-range is `mismatch` rather than
		// treated as already done.
		std::size_t staff_identity_count(const media::manifest_document& document, const std::string& name,
		                                 const std::string& role)
		{
			std::size_t count = 0;
			for(const auto& person: document.staff)
			{
				if(person.name == name && person.role == role)
				{
					++count;
				}
			}
			return count;
		}

		std::size_t alumni_identity_count(const media::manifest_document& document, const std::string& name,
		                                  int grad_year)
		{
			std::size_t count = 0;
			for(const auto& person: document.alumni)
			{
				if(person.name == name && person.grad_year == grad_year)
				{
					++count;
				}
			}
			return count;
		}

		// Two of the three ways staff_identity_check()/alumni_identity_check()
		// below can fail need two DIFFERENT explanations, not one. `mismatch`
		// is a genuine concurrent edit: the row this button was built for moved
		// or was removed, and reloading this screen shows what is there now.
		// `ambiguous` is a different problem `identity_mismatch_message` below
		// describes wrongly if reused for it: nobody's edit moved anything —
		// two rows have shared this identity all along (or a concurrent edit
		// made them), the screen never had grounds to tell them apart, and
		// reloading changes nothing, because the ambiguity is still there.
		// Telling a coach in THAT state "someone else changed the manifest
		// while this screen was open" is false on top of unhelpful: there is
		// no reload that fixes it, only a hand edit that gives the two rows
		// different names or years — and reported this to leave both rows
		// permanently uneditable through this screen with an explanation that
		// blames a concurrent editor who may not exist.
		enum class identity_check
		{
			ok,
			mismatch,
			ambiguous,
		};

		identity_check staff_identity_check(const media::manifest_document& rendered,
		                                    const media::manifest_document& fresh, std::size_t index,
		                                    const std::string& name, const std::string& role)
		{
			// Checked first, ahead of the index/content check below: an
			// ambiguous identity is refused for the SAME underlying reason
			// regardless of whether the row at `index` also happens to carry it
			// right now, so there is no ordering where checking the index first
			// would produce a more correct answer, only a less honest message.
			if(staff_identity_count(rendered, name, role) > 1 || staff_identity_count(fresh, name, role) > 1)
			{
				return identity_check::ambiguous;
			}
			if(index >= fresh.staff.size() || fresh.staff[index].name != name || fresh.staff[index].role != role)
			{
				return identity_check::mismatch;
			}
			return identity_check::ok;
		}

		identity_check alumni_identity_check(const media::manifest_document& rendered,
		                                     const media::manifest_document& fresh, std::size_t index,
		                                     const std::string& name, int grad_year)
		{
			if(alumni_identity_count(rendered, name, grad_year) > 1 || alumni_identity_count(fresh, name, grad_year) > 1)
			{
				return identity_check::ambiguous;
			}
			if(index >= fresh.alumni.size() || fresh.alumni[index].name != name ||
			   fresh.alumni[index].grad_year != grad_year)
			{
				return identity_check::mismatch;
			}
			return identity_check::ok;
		}

		// The remedy named here is the only one that exists: there is no merge
		// control to resolve a collision through the UI, and no uniqueness rule
		// in validate_manifest to have refused it at save time (staff has one;
		// alumni does not — see the class-level comment above). Add refuses a
		// duplicate, but cannot undo one already there.
		std::string staff_ambiguous_message()
		{
			return "Two staff entries share this name and role, so this screen cannot tell them apart, and "
			       "nothing was changed. Reloading will not help — edit media/manifest.json by hand to make them "
			       "distinguishable (change the name or the role on one of them), then reload this screen and try "
			       "again.";
		}

		std::string alumni_ambiguous_message()
		{
			return "Two alumni entries share this name and graduation year, so this screen cannot tell them apart, "
			       "and nothing was changed. Reloading will not help — edit media/manifest.json by hand to make "
			       "them distinguishable (change the name or the graduation year on one of them), then reload this "
			       "screen and try again.";
		}

		// Shared by save_staff/set_staff_published/delete_staff and their
		// alumni counterparts: the identity mismatch/out-of-range case always
		// gets the same explanation, because it is always the same underlying
		// event — someone else's edit landed between this screen's render and
		// this click — regardless of which action was in flight when it was
		// discovered.
		std::string identity_mismatch_message(const std::string& outcome)
		{
			return "This person is no longer listed the way this screen showed them — someone else changed the "
			       "media manifest while this screen was open, and " +
			       outcome + ".";
		}

		people_editor_screen::people_editor_screen(const render_context& ctx, people_view view):
		  admin_shell{screen::people,
		              view == people_view::add_staff    ? "Add a coach"
		              : view == people_view::add_alumni ? "Add an alumnus"
		                                                : "Staff and alumni",
		              access_of(ctx.session)},
		  m_manifest{ctx.manifest},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_ctx{ctx}
		{
			const auto loaded = ctx.manifest.load();
			m_document        = loaded.document;
			m_load_errors     = loaded.errors;

			// Outside m_host, which build() clears: a message about what
			// just happened must survive the rebuild it triggered.
			attach_status("people-editor-summary");
			status().live()->setId("people-editor-live");

			m_host              = body()->addNew<Wt::WContainerWidget>();
			m_picker            = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			m_confirm           = body()->addNew<ui::confirm_popup>("people-confirm");
			m_staff_add_dialog  = body()->addNew<ui::modal_dialog>("staff-add-dialog", "Add a coach");
			m_alumni_add_dialog = body()->addNew<ui::modal_dialog>("alumni-add-dialog", "Add an alumnus");
			m_view              = view;
			m_carry_notice      = ctx.carry_notice;
			build();

			// An Add page without JavaScript came back here: say what it
			// added, and put the focus on the new row's Publish.
			if(m_view == people_view::list && !ctx.carried_notice.empty())
			{
				announce(ctx.carried_notice);
				if(auto* const target = m_host->findById(ctx.carried_focus);
				   target != nullptr && !ctx.carried_focus.empty())
				{
					// The page is plain HTML here, where setFocus writes
					// nothing: autofocus is what the browser reads on load.
					target->setAttributeValue("autofocus", "autofocus");
					target->setFocus();
				}
			}
		}

		void people_editor_screen::report_needs_hand_repair(const std::vector<std::string>& detail)
		{
			const auto joined = text::join(detail, " ");
			report("The manifest file on disk cannot be parsed at all, so nothing was saved. A reload will not "
			       "help — the file itself needs a hand repair before anything here can save again." +
			       (joined.empty() ? std::string{} : " " + joined));
		}

		void people_editor_screen::build()
		{
			m_host->clear();
			++m_build_serial;
			m_staff_heading  = nullptr;
			m_alumni_heading = nullptr;

			if(!m_load_errors.empty())
			{
				// Same reasoning as media_editor_screen::build: an empty list
				// on a broken manifest reads as "the store is empty", and a
				// takedown processed in that state did not apply — so this
				// renders the error and nothing else.
				const auto  joined = text::join(m_load_errors, " ");
				auto* const message =
				  add_paragraph(m_host, "The media manifest could not be read, so nothing here can be edited: " + joined);
				message->setId("people-load-error");
				return;
			}

			if(m_view != people_view::list)
			{
				// An Add page: the form alone, its refusals in the screen's
				// summary.
				build_add_form(m_host, m_view == people_view::add_staff ? person_kind::staff : person_kind::alumni, false);
				return;
			}

			add_paragraph(m_host,
			              "Everyone who appears on the site by name: staff, mentors and alumni. Deleting someone "
			              "here is the takedown a person asked for; unpublishing hides them without losing their "
			              "details.");

			// The confirmation for deleting is on the screen, not in a
			// dialog: the core admin flow works without JavaScript, so
			// window.confirm is not the gate. This sits above every delete
			// control below it. The emphasis is a real <strong> element —
			// set_plain_text would escape markup inside a plain WText,
			// correctly, so the emphasised words are their own element
			// instead.
			auto* const warning = m_host->addNew<Wt::WContainerWidget>();
			warning->setHtmlTagName("p");
			warning->setId("people-delete-warning");
			warning->setStyleClass("delete-warning");

			auto* const warning_lead = warning->addNew<Wt::WText>();
			set_plain_text(warning_lead,
			               "Deleting someone removes their name, role and any note from the site immediately, and ");

			auto* const warning_undo = warning->addNew<Wt::WText>();
			warning_undo->setHtmlTagName("strong");
			set_plain_text(warning_undo, "cannot be undone");

			auto* const warning_mid = warning->addNew<Wt::WText>();
			set_plain_text(warning_mid,
			               ". It also deletes every backup of the media manifest — including backups of edits "
			               "that had nothing to do with them — because a backup still naming someone is a copy "
			               "of exactly what they asked to have removed. If you only want to hide someone for "
			               "now, use ");

			auto* const warning_unpublish = warning->addNew<Wt::WText>();
			warning_unpublish->setHtmlTagName("strong");
			set_plain_text(warning_unpublish, "Unpublish");

			auto* const warning_tail = warning->addNew<Wt::WText>();
			set_plain_text(warning_tail, " instead.");

			// Once per build, not per row: it reads every page, robot and
			// sponsor.
			m_built_refs = collect_image_references(m_ctx, m_document);

			build_staff();
			build_alumni();
		}

		void people_editor_screen::build_staff()
		{
			m_staff_heading = add_heading(m_host, "h2", "Staff");
			m_staff_heading->setId("people-staff-heading");

			for(std::size_t i = 0; i < m_document.staff.size(); ++i)
			{
				const auto& person     = m_document.staff[i];
				const auto  index_text = std::to_string(i);
				const auto  row_label  = "staff row " + std::to_string(i + 1);
				// Captured now, as this row is rendered, and carried into every
				// control below: the identity a mutation must still find at
				// this index when its click lands, not merely an index that
				// happened to be free.
				const auto identity_name = person.name;
				const auto identity_role = person.role;

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form people-row");
				const auto form_id = "staff-form-" + index_text;
				ui::track_dirty(row, form_id);

				add_heading(row, "h3", "Staff row " + std::to_string(i + 1));

				const auto controls =
				  add_staff_fields(row, person_naming{"staff", index_text, row_label}, person, form_id, true);
				const auto& name_field  = controls.name;
				const auto& asset_field = controls.asset;
				const auto& place       = controls.place;

				// Both photo boxes delete an image, so they are offered only
				// where Delete is (see below).
				const bool may_delete = may_edit_content(m_session);
				const auto choice =
				  may_delete ? add_photo_choice(row, "staff", index_text, row_label, person.asset_key) : photo_choice{};
				auto* const photo_box           = choice.delete_box;
				auto* const replace_box         = choice.replace_box;
				const auto  offered_replace_key = replace_box != nullptr ? person.asset_key : std::string{};

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button =
				  ui::add_button(actions, "Save", ui::button_kind::primary, "staff-save-" + index_text);
				ui::follow_dirty(save_button, form_id, "Save", "people-editor-summary", m_saved_form == form_id);
				auto* const role_control    = controls.role;
				auto* const email_control   = controls.email;
				auto* const ordinal_control = controls.ordinal;
				auto* const asset_control   = asset_field.control;
				save_button->clicked().connect([this, index = i, identity_name, identity_role, name_field, role_control,
				                                email_control, ordinal_control, asset_control, place, replace_box,
				                                offered_replace_key] {
					save_staff(index, identity_name, identity_role, name_field, role_control, email_control, ordinal_control,
					           asset_control, place, replace_box, offered_replace_key);
				});

				// Published toggles both ways through the one button: its id
				// and label follow the row's current state, so "Unpublish"
				// only ever appears on a published row and vice versa.
				const auto  next_published = !person.published;
				auto* const publish_button =
				  ui::add_button(actions, person.published ? "Unpublish" : "Publish", ui::button_kind::secondary,
				                 (person.published ? "staff-unpublish-" : "staff-publish-") + index_text);
				publish_button->clicked().connect([this, index = i, identity_name, identity_role, next_published] {
					set_staff_published(index, identity_name, identity_role, next_published);
				});

				// Not offered at all to a session that may no longer edit this
				// site's content. Only the DELETE: Publish/Unpublish beside it
				// is reversible from this same screen with one more press, and
				// this site gates the writes that cannot be taken back. See
				// delete_staff() for the write-time half.
				if(!may_delete)
				{
					continue;
				}

				auto* const delete_button =
				  ui::add_button(actions, "Delete", ui::button_kind::destructive, "staff-delete-" + index_text);
				const auto offered_key = photo_box != nullptr ? person.asset_key : std::string{};
				delete_button->clicked().connect([this, row, actions, delete_button, index = i, index_text, identity_name,
				                                  identity_role, photo_box, offered_key] {
					ask_delete(row, actions, delete_button, "staff-delete-confirm-" + index_text, identity_name, photo_box,
					           true, [this, index, identity_name, identity_role, offered_key](bool with_photo) {
						           delete_staff(index, identity_name, identity_role, with_photo, offered_key);
					           });
				});
			}

			add_add_control(person_kind::staff);
		}

		void people_editor_screen::build_alumni()
		{
			m_alumni_heading = add_heading(m_host, "h2", "Alumni");
			m_alumni_heading->setId("people-alumni-heading");

			for(std::size_t i = 0; i < m_document.alumni.size(); ++i)
			{
				const auto& person     = m_document.alumni[i];
				const auto  index_text = std::to_string(i);
				const auto  row_label  = "alumni row " + std::to_string(i + 1);
				// Same reasoning as build_staff's identity_name/identity_role.
				const auto identity_name      = person.name;
				const auto identity_grad_year = person.grad_year;

				auto* const row = m_host->addNew<Wt::WContainerWidget>();
				row->setStyleClass("admin-form people-row");
				const auto form_id = "alumni-form-" + index_text;
				ui::track_dirty(row, form_id);

				add_heading(row, "h3", "Alumni row " + std::to_string(i + 1));

				const auto controls =
				  add_alumni_fields(row, person_naming{"alumni", index_text, row_label}, person, form_id);
				const auto& name_field  = controls.name;
				const auto& asset_field = controls.asset;
				const auto& place       = controls.place;

				const bool may_delete = may_edit_content(m_session);
				const auto choice =
				  may_delete ? add_photo_choice(row, "alumni", index_text, row_label, person.asset_key) : photo_choice{};
				auto* const photo_box           = choice.delete_box;
				auto* const replace_box         = choice.replace_box;
				const auto  offered_replace_key = replace_box != nullptr ? person.asset_key : std::string{};

				auto* const actions = row->addNew<Wt::WContainerWidget>();
				actions->setStyleClass("admin-actions");

				auto* const save_button =
				  ui::add_button(actions, "Save", ui::button_kind::primary, "alumni-save-" + index_text);
				ui::follow_dirty(save_button, form_id, "Save", "people-editor-summary", m_saved_form == form_id);
				const auto& year_field    = controls.year;
				auto* const role_control  = controls.role;
				auto* const note_control  = controls.note;
				auto* const asset_control = asset_field.control;
				save_button->clicked().connect([this, index = i, identity_name, identity_grad_year, name_field, year_field,
				                                role_control, note_control, asset_control, place, replace_box,
				                                offered_replace_key] {
					save_alumni(index, identity_name, identity_grad_year, name_field, year_field, role_control, note_control,
					            asset_control, place, replace_box, offered_replace_key);
				});

				const auto  next_published = !person.published;
				auto* const publish_button =
				  ui::add_button(actions, person.published ? "Unpublish" : "Publish", ui::button_kind::secondary,
				                 (person.published ? "alumni-unpublish-" : "alumni-publish-") + index_text);
				publish_button->clicked().connect([this, index = i, identity_name, identity_grad_year, next_published] {
					set_alumni_published(index, identity_name, identity_grad_year, next_published);
				});

				// Not offered at all to a session that may no longer edit this
				// site's content. Only the DELETE: Publish/Unpublish beside it
				// is reversible from this same screen with one more press, and
				// this site gates the writes that cannot be taken back. See
				// delete_alumni() for the write-time half.
				if(!may_delete)
				{
					continue;
				}

				auto* const delete_button =
				  ui::add_button(actions, "Delete", ui::button_kind::destructive, "alumni-delete-" + index_text);
				const auto offered_key = photo_box != nullptr ? person.asset_key : std::string{};
				delete_button->clicked().connect([this, row, actions, delete_button, index = i, index_text, identity_name,
				                                  identity_grad_year, photo_box, offered_key] {
					ask_delete(row, actions, delete_button, "alumni-delete-confirm-" + index_text, identity_name, photo_box,
					           false, [this, index, identity_name, identity_grad_year, offered_key](bool with_photo) {
						           delete_alumni(index, identity_name, identity_grad_year, with_photo, offered_key);
					           });
				});
			}

			add_add_control(person_kind::alumni);
		}

		void people_editor_screen::add_add_control(person_kind kind)
		{
			const std::string id    = std::string{kind_text(kind)} + "-add";
			const std::string label = kind == person_kind::staff ? "+ Add coach" : "+ Add alumnus";
			auto* const       row   = m_host->addNew<Wt::WContainerWidget>();
			row->setStyleClass("people-add");
			row->addNew<ui::scripted_slot>(
			  [this, kind, id, label](Wt::WContainerWidget* slot) {
				  auto* const add = ui::add_button(slot, label, ui::button_kind::secondary, id, ui::button_size::small);
				  add->clicked().connect([this, kind] { open_add(kind); });
			  },
			  [kind, id, label](Wt::WContainerWidget* slot) {
				  auto* const link = slot->addNew<Wt::WAnchor>(ui::page_link(add_path(kind)));
				  ui::set_plain_text(link, label);
				  link->setId(id);
				  ui::style_as_button(link, ui::button_kind::secondary, ui::button_size::small);
			  });
		}

		Wt::WFormWidget* people_editor_screen::build_add_form(Wt::WContainerWidget* parent, person_kind kind,
		                                                      bool in_popup)
		{
			const std::string kind_name = std::string{kind_text(kind)};
			const auto        form_id   = kind_name + "-add-form";
			auto* const       form      = parent->addNew<Wt::WContainerWidget>();
			form->setStyleClass("admin-form people-add-form");
			ui::track_dirty(form, form_id);

			// The popup's own summary, or the screen's on the page.
			const auto say =
			  in_popup
			    ? std::function<void(const std::string&)>{[this](const std::string& message) {
				      m_add_status.report(message);
			      }}
			    : std::function<void(const std::string&)>{[this](const std::string& message) { report(message); }};
			const std::string   summary_id = in_popup ? kind_name + "-add-summary" : "people-editor-summary";
			const person_naming naming{kind_name, "", ""};

			Wt::WFormWidget*      name_control = nullptr;
			std::function<void()> press;
			if(kind == person_kind::staff)
			{
				const auto controls =
				  std::make_shared<staff_controls>(add_staff_fields(form, naming, staff_entry{}, form_id, false));
				name_control = controls->name.control;
				press        = [this, controls, say, in_popup] {
          const auto name = trim(controls->name.control->valueText().toUTF8());
          after_add(person_kind::staff, add_staff(*controls, say), name, in_popup);
				};
			}
			else
			{
				const auto controls =
				  std::make_shared<alumni_controls>(add_alumni_fields(form, naming, alumni_entry{}, form_id));
				name_control = controls->name.control;
				press        = [this, controls, say, in_popup] {
          const auto name = trim(controls->name.control->valueText().toUTF8());
          after_add(person_kind::alumni, add_alumni(*controls, say), name, in_popup);
				};
			}

			auto* const actions = form->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");
			const std::string label = kind == person_kind::staff ? "Add coach" : "Add alumnus";
			auto* const       save  = ui::add_button(actions, label, ui::button_kind::primary, kind_name + "-add-save");
			// Without JavaScript the page is one form: the browser's own
			// required check would stop the press before the server could say
			// what is missing in the site's words.
			save->setAttributeValue("formnovalidate", "formnovalidate");
			ui::follow_dirty(save, form_id, label, summary_id);
			save->clicked().connect([this, kind, in_popup, press] {
				// A press from a popup since closed (a second click in flight)
				// adds nobody.
				if(in_popup && !(kind == person_kind::staff ? m_staff_add_dialog : m_alumni_add_dialog)->is_open())
				{
					return;
				}
				press();
			});

			if(in_popup)
			{
				auto* const cancel =
				  ui::add_button(actions, "Cancel", ui::button_kind::secondary, kind_name + "-add-cancel");
				cancel->setAttributeValue("type", "button");
				cancel->setAttributeValue("data-dialog-action", "request-close");
			}
			else
			{
				auto* const back = actions->addNew<Wt::WAnchor>(ui::page_link("/admin/media/people"));
				ui::set_plain_text(back, "Back to staff and alumni");
				back->setId("people-add-back");
			}
			return name_control;
		}

		void people_editor_screen::open_add(person_kind kind)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			auto* const dialog  = kind == person_kind::staff ? m_staff_add_dialog : m_alumni_add_dialog;
			auto* const content = dialog->content();
			content->clear();
			// One new div, so everything below it is written as HTML.
			auto* const holder = content->addNew<Wt::WContainerWidget>();
			m_add_status.attach(holder, std::string{kind_text(kind)} + "-add-summary", false);
			auto* const name = build_add_form(holder, kind, true);
			dialog->open();
			name->setFocus();
		}

		people_editor_screen::add_outcome people_editor_screen::add_staff(
		  const staff_controls& c, const std::function<void(const std::string&)>& say)
		{
			using result = add_outcome::result;
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return {result::signed_out};
			}
			if(const auto refusal = content_write_refusal(m_session, "added"); !refusal.empty())
			{
				say(refusal);
				return {result::refused};
			}
			clear_field_error(c.name);
			const auto name = trim(c.name.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(c.name, "A name is required.");
				say("Not added: a name is required.");
				return {result::refused};
			}
			const auto role      = trim(c.role->valueText().toUTF8());
			const auto email     = trim(c.email->valueText().toUTF8());
			const auto asset_key = trim(c.asset.control->valueText().toUTF8());
			const auto words     = photo_words(c.place, asset_key, say);
			if(!words.has_value())
			{
				return {result::refused};
			}

			bool       listed  = false;
			const auto held    = m_manifest.hold_writes();
			const auto outcome = apply(
			  [&name, &role, &email, &asset_key, &words, &listed](media::manifest_document& document) -> bool {
				  // On the fresh document, under the write lock: a second
				  // (name, role) is a row this screen could no longer tell
				  // from the first.
				  if(staff_identity_count(document, name, role) > 0)
				  {
					  listed = true;
					  return false;
				  }
				  staff_entry person;
				  person.name      = name;
				  person.role      = role;
				  person.email     = email;
				  person.ordinal   = next_staff_ordinal(document.staff);
				  person.asset_key = asset_key;
				  person.words     = *words;
				  person.published = false;
				  document.staff.push_back(std::move(person));
				  return true;
			  },
			  [&name] { return added_sentence(name); });
			if(listed)
			{
				// Refused like any other check on the form: the typing kept,
				// the Name field marked.
				set_field_error(c.name, std::string{staff_listed_sentence});
				say(std::string{staff_listed_sentence});
				return {result::refused};
			}
			if(!outcome.saved)
			{
				return {result::failed};
			}
			for(std::size_t i = 0; i < m_document.staff.size(); ++i)
			{
				if(m_document.staff[i].name == name && m_document.staff[i].role == role)
				{
					return {result::added, i};
				}
			}
			return {result::failed};
		}

		people_editor_screen::add_outcome people_editor_screen::add_alumni(
		  const alumni_controls& c, const std::function<void(const std::string&)>& say)
		{
			using result = add_outcome::result;
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return {result::signed_out};
			}
			if(const auto refusal = content_write_refusal(m_session, "added"); !refusal.empty())
			{
				say(refusal);
				return {result::refused};
			}
			clear_field_error(c.name);
			clear_field_error(c.year);
			const auto name = trim(c.name.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(c.name, "A name is required.");
				say("Not added: a name is required.");
				return {result::refused};
			}
			const auto year = parse_grad_year(c.year.control->valueText().toUTF8());
			if(!year.has_value())
			{
				set_field_error(c.year, std::string{year_sentence});
				say(std::string{year_sentence});
				return {result::refused};
			}
			const auto team_role = trim(c.role->valueText().toUTF8());
			const auto note      = trim(c.note->valueText().toUTF8());
			const auto asset_key = trim(c.asset.control->valueText().toUTF8());
			const auto words     = photo_words(c.place, asset_key, say);
			if(!words.has_value())
			{
				return {result::refused};
			}

			const int  grad_year = *year;
			bool       listed    = false;
			const auto held      = m_manifest.hold_writes();
			const auto outcome   = apply(
        [&name, grad_year, &team_role, &note, &asset_key, &words,
         &listed](media::manifest_document& document) -> bool {
          if(alumni_identity_count(document, name, grad_year) > 0)
          {
            listed = true;
            return false;
          }
          alumni_entry person;
          person.name      = name;
          person.grad_year = grad_year;
          person.team_role = team_role;
          person.note      = note;
          person.asset_key = asset_key;
          person.words     = *words;
          person.published = false;
          const auto at    = alumni_insert_at(document.alumni, grad_year);
          document.alumni.insert(document.alumni.begin() + static_cast<std::ptrdiff_t>(at), std::move(person));
          return true;
        },
        [&name] { return added_sentence(name); });
			if(listed)
			{
				set_field_error(c.name, std::string{alumni_listed_sentence});
				say(std::string{alumni_listed_sentence});
				return {result::refused};
			}
			if(!outcome.saved)
			{
				return {result::failed};
			}
			for(std::size_t i = 0; i < m_document.alumni.size(); ++i)
			{
				if(m_document.alumni[i].name == name && m_document.alumni[i].grad_year == grad_year)
				{
					return {result::added, i};
				}
			}
			return {result::failed};
		}

		void people_editor_screen::after_add(person_kind kind, const add_outcome& outcome, const std::string& name,
		                                     bool in_popup)
		{
			using result = add_outcome::result;
			if(outcome.what == result::signed_out || outcome.what == result::refused)
			{
				return;
			}
			if(!in_popup)
			{
				if(outcome.what != result::added)
				{
					// The screen's summary says why, over the form.
					return;
				}
				// Back to the list, which says what was added and focuses the
				// new row's Publish. As northtown_app::navigate_now: marked
				// new but not rendered, so a post without JavaScript is
				// answered with a 302 to the list, in this session.
				if(m_carry_notice)
				{
					m_carry_notice(added_sentence(name),
					               std::string{kind_text(kind)} + "-publish-" + std::to_string(outcome.index));
				}
				auto* const app = Wt::WApplication::instance();
				app->setInternalPath("/admin/media/people", false);
				app->internalPathChanged().emit(app->internalPath());
				return;
			}
			auto* const dialog = kind == person_kind::staff ? m_staff_add_dialog : m_alumni_add_dialog;
			if(outcome.what == result::added)
			{
				const auto publish_id = std::string{kind_text(kind)} + "-publish-" + std::to_string(outcome.index);
				if(auto* const publish = m_host->findById(publish_id); publish != nullptr)
				{
					dialog->return_focus_to(*publish);
				}
			}
			else if(status().summary() != nullptr)
			{
				// The write failed: the screen's summary says why.
				dialog->return_focus_to(*status().summary());
			}
			dialog->close();
		}

		staff_controls people_editor_screen::add_staff_fields(Wt::WContainerWidget* form, const person_naming& naming,
		                                                      const staff_entry& person, const std::string& form_id,
		                                                      bool with_order)
		{
			staff_controls c;
			c.name =
			  add_form_field(form, naming.id("name"), naming.label("Name"), std::make_unique<Wt::WLineEdit>(), true);
			c.name.control->setValueText(Wt::WString::fromUTF8(person.name));

			c.role =
			  add_form_field(form, naming.id("role"), naming.label("Role"), std::make_unique<Wt::WLineEdit>(), false)
			    .control;
			c.role->setValueText(Wt::WString::fromUTF8(person.role));

			c.email =
			  add_form_field(form, naming.id("email"), naming.label("Email"), std::make_unique<Wt::WLineEdit>(), false)
			    .control;
			c.email->setValueText(Wt::WString::fromUTF8(person.email));

			if(with_order)
			{
				c.ordinal = add_form_field(form, naming.id("ordinal"), naming.label("Order"),
				                           std::make_unique<Wt::WLineEdit>(), false)
				              .control;
				c.ordinal->setValueText(std::to_string(person.ordinal));
				// type=number is a native input attribute, so the field
				// still constrains input with JavaScript off.
				c.ordinal->setAttributeValue("type", "number");
			}

			// The coach's photo, exactly as an alumnus's: the key, the picker
			// beside it, and the preview that comes with it.
			c.asset =
			  add_form_field(form, naming.id("asset"), naming.label("Photo"), std::make_unique<Wt::WLineEdit>(), false);
			c.asset.control->setValueText(Wt::WString::fromUTF8(person.asset_key));
			add_choose_image_button(
			  form, *m_picker, m_ctx, c.asset, naming.label("Photo"),
			  [this](const std::string& message) { announce(message); }, std::nullopt,
			  [form_id] { ui::mark_changed(form_id); });
			// The photo's words on this person's form: the place is the
			// person, so a change of name or role keeps them.
			c.place = add_photo_place(form, naming.photo_prefix(), c.asset.control, person.asset_key, person.words);
			// A key typed and left is judged by the fields, so one typed back
			// is no change; a picked photo is marked by the picker itself
			// (above), and stays a change until a save.
			c.asset.control->changed().connect(this, [form_id] { ui::recheck_dirty(form_id); });
			return c;
		}

		alumni_controls people_editor_screen::add_alumni_fields(Wt::WContainerWidget* form,
		                                                        const person_naming&  naming,
		                                                        const alumni_entry& person, const std::string& form_id)
		{
			alumni_controls c;
			c.name =
			  add_form_field(form, naming.id("name"), naming.label("Name"), std::make_unique<Wt::WLineEdit>(), true);
			c.name.control->setValueText(Wt::WString::fromUTF8(person.name));

			c.year = add_form_field(form, naming.id("year"), naming.label("Graduation year"),
			                        std::make_unique<Wt::WLineEdit>(), false);
			// No year (0) is drawn blank, as the Add form starts.
			c.year.control->setValueText(person.grad_year == 0 ? std::string{} : std::to_string(person.grad_year));
			// Text, not type=number: a browser posts "" for a number it
			// cannot read, which would reach the server as no year at all.
			// The server reads what was typed and refuses it in its own words.
			c.year.control->setAttributeValue("inputmode", "numeric");
			c.year.control->setAttributeValue("autocomplete", "off");

			c.role = add_form_field(form, naming.id("role"), naming.label("Team role"),
			                        std::make_unique<Wt::WLineEdit>(), false)
			           .control;
			c.role->setValueText(Wt::WString::fromUTF8(person.team_role));

			c.note =
			  add_form_field(form, naming.id("note"), naming.label("Note"), std::make_unique<Wt::WLineEdit>(), false)
			    .control;
			c.note->setValueText(Wt::WString::fromUTF8(person.note));

			c.asset =
			  add_form_field(form, naming.id("asset"), naming.label("Photo"), std::make_unique<Wt::WLineEdit>(), false);
			c.asset.control->setValueText(Wt::WString::fromUTF8(person.asset_key));
			add_choose_image_button(
			  form, *m_picker, m_ctx, c.asset, naming.label("Photo"),
			  [this](const std::string& message) { announce(message); }, std::nullopt,
			  [form_id] { ui::mark_changed(form_id); });
			c.place = add_photo_place(form, naming.photo_prefix(), c.asset.control, person.asset_key, person.words);
			c.asset.control->changed().connect(this, [form_id] { ui::recheck_dirty(form_id); });
			return c;
		}

		void people_editor_screen::save_staff(std::size_t index, std::string identity_name, std::string identity_role,
		                                      form_field name_field, Wt::WFormWidget* role_control,
		                                      Wt::WFormWidget* email_control, Wt::WFormWidget* ordinal_control,
		                                      Wt::WFormWidget* asset_control, photo_place place,
		                                      Wt::WCheckBox* replace_box, std::string offered_key)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "saved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			// Read NOW: apply() rebuilds the screen, which deletes the box.
			const bool with_photo = replace_box != nullptr && replace_box->isChecked();

			clear_field_error(name_field);

			const auto name = trim(name_field.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(name_field, "A name is required.");
				report("Not saved: a name is required.");
				return;
			}

			const auto role  = trim(role_control->valueText().toUTF8());
			const auto email = trim(email_control->valueText().toUTF8());
			// Read as raw text, not parsed yet: parse_int's fallback has to
			// be the value actually on disk at save time, not the one this
			// screen rendered with, so parsing waits until the freshly
			// reloaded row is in hand inside the mutate lambda below.
			const auto ordinal_text = ordinal_control->valueText().toUTF8();
			const auto asset_key    = trim(asset_control->valueText().toUTF8());
			const auto words        = photo_words(place, asset_key, [this](const std::string& s) { report(s); });
			if(!words.has_value())
			{
				return;
			}

			if(const auto refusal = photo_change_refusal(with_photo, asset_key, offered_key); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			photo_takedown photo;
			// Held through apply() AND the photo's file removal after it
			// (recursive, so apply's own hold nests). Released between them,
			// an upload under the freed key could publish img/<same file>
			// before remove_unnamed_file ran, checked against this screen's
			// copy of the manifest, and deleted the new upload's file.
			const auto held    = m_manifest.hold_writes();
			m_saving_form      = "staff-form-" + std::to_string(index);
			const auto outcome = apply(
			  [this, index, identity_name, identity_role, name, role, email, ordinal_text, asset_key, with_photo,
			   &offered_key, &photo, &words](media::manifest_document& document) -> bool {
				  switch(staff_identity_check(m_document, document, index, identity_name, identity_role))
				  {
				  case identity_check::ambiguous:
					  report(staff_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  // Someone else's edit moved or removed this row between this
					  // screen's render and this click — checked by identity, not
					  // merely by whether the index is still in range, because an
					  // in-range index can just as easily now belong to a
					  // different person.
					  report(identity_mismatch_message("nothing was saved"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  auto& person = document.staff[index];
				  // Before the new key is written: the person's own row is the
				  // one use of the previous photo the check expects.
				  photo            = detach_previous_photo(document, person.asset_key, asset_key, with_photo, offered_key);
				  person.name      = name;
				  person.role      = role;
				  person.email     = email;
				  person.ordinal   = parse_int(ordinal_text, person.ordinal);
				  person.asset_key = asset_key;
				  person.words     = *words;
				  return true;
			  },
			  [&photo] { return photo_change_confirmation(photo); });
			m_saving_form.clear();

			finish_photo_change(outcome, photo);
		}

		std::optional<media::place_words> people_editor_screen::photo_words(
		  const photo_place& place, const std::string& asset_key, const std::function<void(const std::string&)>& say)
		{
			clear_field_error(place.fields.alt);
			auto& drawn = *place.drawn;
			if(asset_key != drawn.key)
			{
				if(place.fields.get() == drawn.words)
				{
					place.follow(asset_key);
				}
				else
				{
					place.drawn_for(asset_key, place.fields.get());
					place.fields.box->setHidden(asset_key.empty());
				}
			}
			if(asset_key.empty())
			{
				return media::place_words{};
			}
			auto words = place.fields.get();
			// A missing image has nothing to describe; whatever was typed
			// is kept for when it arrives.
			if(!media::has_image_to_describe(m_manifest.load(), asset_key))
			{
				return words;
			}
			if(!words.described())
			{
				// "photo" for the row's own, "image" for one chosen since.
				const auto sentence = std::string{asset_key == drawn.own_key ? undescribed_photo : undescribed_image};
				set_field_error(place.fields.alt, sentence);
				say(sentence);
				return std::nullopt;
			}
			return words;
		}

		void people_editor_screen::set_staff_published(std::size_t index, std::string identity_name,
		                                               std::string identity_role, bool published)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "changed"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			apply(
			  [this, index, identity_name, identity_role, published](media::manifest_document& document) -> bool {
				  switch(staff_identity_check(m_document, document, index, identity_name, identity_role))
				  {
				  case identity_check::ambiguous:
					  report(staff_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report(identity_mismatch_message("nothing changed"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  document.staff[index].published = published;
				  return true;
			  },
			  [published] {
				  return published ? std::string{"Published. They are visible on the site again."}
				                   : std::string{"Unpublished. They are hidden from the site, but still listed here."};
			  });
		}

		void people_editor_screen::ask_delete(Wt::WContainerWidget* row, Wt::WContainerWidget* actions,
		                                      Wt::WPushButton* opener, const std::string& confirm_id,
		                                      const std::string& name, Wt::WCheckBox* photo_box, bool staff,
		                                      std::function<void(bool with_photo)> perform)
		{
			// Read NOW, as the question is asked: it says whether the photo
			// goes too, so the answer acts on what it said.
			const bool       with_photo = photo_box != nullptr && photo_box->isChecked();
			ui::confirmation c{
			  .question    = "Delete " + name + "?",
			  .explanation = std::string{"This removes their name, role and note from the site at once and cannot "
			                             "be undone."} +
			                 (with_photo ? " Their photo is deleted too." : ""),
			  .safe_label   = "Cancel",
			  .action_label = "Delete",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = confirm_id,
			  .must_type    = std::nullopt,
			  .on_confirm   = {},
			  .on_cancel    = {},
			  .details      = {},
			};

			// The question named the photo's fate as the box stood when it was
			// asked. Without JavaScript the box stays live under the question
			// (and every press posts it), so the answer checks it again: a box
			// changed since asks again with the words it says now, and nothing
			// is removed against what the person sees.
			const auto box_changed = [photo_box, with_photo] {
				return (photo_box != nullptr && photo_box->isChecked()) != with_photo;
			};
			const auto ask_again = [this, row, actions, opener, confirm_id, name, photo_box, staff, perform] {
				ask_delete(row, actions, opener, confirm_id, name, photo_box, staff, perform);
			};

			if(Wt::WApplication::instance()->environment().ajax())
			{
				c.on_confirm = [this, perform, with_photo, staff, box_changed, ask_again](const std::string&) {
					if(box_changed())
					{
						// Asked from inside the answer: the popup stays open
						// with the new words.
						ask_again();
						return;
					}
					perform(with_photo);
					// The row and its Delete are gone (or, refused, a summary
					// says why): focus goes there, not to the opener's id,
					// which the next person's row may now carry.
					m_confirm->focus_after(status(), staff ? m_staff_heading : m_alumni_heading);
				};
				m_confirm->ask(std::move(c), *opener);
				return;
			}

			// Without JavaScript: in place of the row's buttons, the same ids.
			auto box = std::make_shared<Wt::WContainerWidget*>(nullptr);
			// The question goes and the row's buttons come back. Kept alive in
			// m_retired_question: its own button's click is what is running.
			const auto put_back = [this, row, actions, box] {
				m_retired_question = row->removeWidget(*box);
				actions->show();
			};
			c.on_confirm = [this, perform, with_photo, box_changed, ask_again, put_back](const std::string&) {
				if(box_changed())
				{
					put_back();
					ask_again();
					return;
				}
				// Every outcome that rebuilds m_host takes the question with
				// it; one that does not (the manifest unreadable, or a save
				// refused) must not leave it standing over hidden buttons.
				const auto built = m_build_serial;
				perform(with_photo);
				if(m_build_serial == built)
				{
					put_back();
				}
			};
			c.on_cancel = put_back;
			actions->hide();
			*box = ui::add_inline_confirmation(row, std::move(c), ui::inline_focus::safe);
		}

		void people_editor_screen::delete_staff(std::size_t index, std::string identity_name,
		                                        std::string identity_role, bool with_photo, std::string offered_key)
		{
			// The actor's ROW, re-read here and nowhere earlier, and this is
			// the delete on this site that needs it most: apply() rewrites the
			// manifest without the person and purge_backups() (in
			// finish_takedown) then discards the WHOLE backup directory, not
			// the copies naming them.
			// No revision, no soft delete, no undo — and the data is minors'
			// and staff PII. "removed", not "deleted", because that is the
			// word every other message on this screen uses.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out, "removed");
			   !refusal.empty())
			{
				// report() clears the live region itself — an EARLIER press on
				// this same screen may have left "Removed. Their details are
				// gone from the site and from every backup." sitting there, and
				// a refusal rendered beside it reads as though the takedown
				// both worked and did not. See widgets/status_region.hpp; this
				// screen used to do the clearing by hand at five sites.
				build();
				report(refusal);
				return;
			}

			photo_takedown photo;
			// Through the file removal too: see save_staff.
			const auto held    = m_manifest.hold_writes();
			const auto outcome = apply(
			  [this, index, identity_name, identity_role, with_photo, &offered_key,
			   &photo](media::manifest_document& document) -> bool {
				  // Unlike media_editor_screen::delete_asset, a missing/mismatched
				  // row here is NEVER treated as "already done" — an index cannot
				  // tell an already-deleted row apart from a different row that now
				  // occupies that position, and returning true for the latter would
				  // both delete the wrong person AND let finish_takedown's
				  // purge_backups() run on a save that did not do what it claimed.
				  switch(staff_identity_check(m_document, document, index, identity_name, identity_role))
				  {
				  case identity_check::ambiguous:
					  report(staff_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report(identity_mismatch_message("nothing was removed"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  if(with_photo)
				  {
					  photo = detach_person_photo(document, document.staff[index].asset_key, offered_key);
				  }
				  document.staff.erase(document.staff.begin() + static_cast<std::ptrdiff_t>(index));
				  return true;
			  },
			  [&identity_name, &photo] { return takedown_confirmation(identity_name, photo); });

			finish_takedown(outcome, identity_name, photo);
		}

		void people_editor_screen::finish_takedown(const apply_outcome& outcome, const std::string& name,
		                                           const photo_takedown& photo)
		{
			if(!outcome.saved)
			{
				// apply() has already reported why — a broken manifest (via
				// report_needs_hand_repair) or the identity mismatch reported
				// by delete_staff's or delete_alumni's mutation. Either way,
				// stop here: purging now would discard the rollback for a
				// delete that never took, for someone who is — as far as this
				// click can tell — still on the site. Nor is the photo's file
				// touched: its entry was never removed from the file on disk.
				return;
			}

			// The photo's file, now that the save that removed its entry
			// (with the person, in one write) has happened: THE MANIFEST
			// FIRST, the file second, by remove_unnamed_file's rules. Before
			// the purge, and whatever the rescan said — the entry is gone from
			// the file on disk either way, and a file left in img/ is public.
			std::string file_failure;
			if(photo.path.has_value())
			{
				strip_from_copies(photo.key);
				const auto fate = remove_unnamed_file(m_ctx, m_document, *photo.path, photo.key);
				if(fate == file_fate::failed)
				{
					file_failure = "Removed " + name +
					               ", but their photo's file could not be deleted. It is listed on the dashboard under "
					               "image files not in the image list; delete it there to finish the takedown.";
				}
				else if(fate == file_fate::shared)
				{
					// Another image-list entry names the same file under a
					// different key. Deleting it would break that image, so
					// it stays — but it IS the person's photo, still served
					// from img/, so the takedown is not finished and must not
					// be announced as though it were.
					const auto other = media::entry_naming(m_document, m_ctx.media_dir, *photo.path);
					file_failure     = "Removed " + name + ", but their photo's file is also used by " +
					               (other.has_value() ? "the image " + *other : std::string{"another image"}) +
					               ", so it was kept. Delete or replace that image on /admin/media to finish the "
					               "takedown.";
				}
			}
			const auto with_file_failure = [&file_failure](const std::string& sentence) {
				return file_failure.empty() ? sentence : file_failure + " " + sentence;
			};

			if(outcome.rescan_incomplete)
			{
				// The manifest was rewritten without this person — the write
				// itself is a fact — but save()'s own rescan could not
				// confirm the derived database (what the live site actually
				// reads) was reconciled against that write. "Gone from the
				// site" is not yet true, so purging every backup now would be
				// exactly the premature purge apply()'s own class comment
				// warns against: the person still live, and the rollback
				// that could have caught it destroyed anyway. Skip it.
				//
				// apply() itself already reported its OWN milder caveat for
				// this same result — see its rescan_incomplete branch — into
				// the summary, not the live region, so there is nothing this
				// click just announced. report() clears it regardless, which
				// matters because the live region persists across clicks: an
				// EARLIER click may have left a stale "Removed. Gone from every
				// backup." from a takedown that genuinely completed, and it
				// must not still be on screen beside this one's "not complete
				// yet".
				report(with_file_failure("Removed from the manifest, but the site's copy could not be refreshed, so "
				                         "the takedown is not complete yet — restart the server and check the log."));
				return;
			}

			// AFTER the save, and unconditionally once it succeeded. Every
			// backup, not the ones naming this person — see
			// people_editor.hpp and manifest_writer::purge_backups.
			m_manifest.purge_backups();
			if(!m_manifest.backups_dir_is_empty())
			{
				// purge_backups()'s own count cannot distinguish "removed
				// everything" from "removed most of it", and
				// backups_dir_is_empty() fails closed for the same reason —
				// so "I could not tell" and "there is still a backup" read
				// the same to whoever is watching this screen.
				//
				// The live region already announced "gone from ... every
				// backup" inside apply() above, before this purge ran. report()
				// clears it, so it does not keep saying that alongside the
				// summary below now saying the opposite.
				report(with_file_failure("Removed, but backups may remain in " + m_manifest.backups_dir().string() +
				                         " and the takedown is not complete. Check that directory by hand."));
				return;
			}
			if(!file_failure.empty())
			{
				// report() clears the live region's "Removed <name> and
				// their photo.", which this contradicts.
				report(file_failure);
			}
		}

		people_editor_screen::photo_takedown people_editor_screen::detach_person_photo(
		  media::manifest_document& document, const std::string& key, const std::string& offered_key)
		{
			photo_takedown photo;
			photo.key = key;
			if(key != offered_key)
			{
				// The box was about the photo this row showed. A photo set
				// since (or cleared) is not what anyone agreed to delete.
				photo.kept_changed = true;
				return photo;
			}
			if(key.empty())
			{
				return photo;
			}
			// Drafts included: a draft that places the photo shows it the
			// moment it is published, so a takedown keeps it and says which.
			// Working copies are not: a takedown overrides them, and the key
			// is stripped from each once the save has happened
			// (strip_from_copies), since nobody but a copy's owner could
			// otherwise ever let the photo go.
			const auto refs = without_copies(collect_image_references(m_ctx, document));
			if(!photo_used_only_by_its_person(refs, key))
			{
				auto drafts = drafts_using(refs, key);
				if(!drafts.empty() && photo_used_only_by_its_person(live_references(refs), key))
				{
					photo.kept_for_drafts = std::move(drafts);
				}
				else
				{
					photo.kept_in_use = true;
				}
				return photo;
			}
			photo.path = detach_asset(document, key);
			return photo;
		}

		std::string people_editor_screen::takedown_confirmation(const std::string& name, const photo_takedown& photo)
		{
			if(photo.path.has_value())
			{
				return "Removed " + name + " and their photo.";
			}
			if(photo.kept_changed)
			{
				return "Removed " + name + ". Their photo changed since this page loaded, so it was kept.";
			}
			if(photo.kept_in_use)
			{
				return "Removed " + name + ". Their photo is now also used elsewhere, so it was kept.";
			}
			if(!photo.kept_for_drafts.empty())
			{
				return "Removed " + name +
				       ". Their photo was kept because a draft uses it: " + text::join(photo.kept_for_drafts, "; ") + ".";
			}
			return "Removed. Their details are gone from the site and from every backup.";
		}

		people_editor_screen::photo_choice people_editor_screen::add_photo_choice(Wt::WContainerWidget* row,
		                                                                          const std::string&    prefix,
		                                                                          const std::string&    index_text,
		                                                                          const std::string&    row_label,
		                                                                          const std::string&    asset_key)
		{
			// A key naming nothing in the image list has no photo to delete:
			// it is on the dashboard's Missing list, not this row's business.
			if(asset_key.empty() || std::ranges::none_of(m_document.assets, [&asset_key](const asset_entry& a) {
				   return a.key == asset_key;
			   }))
			{
				return {};
			}
			// Working copies never keep a person's photo: see detach_person_photo.
			const auto refs = without_copies(m_built_refs);
			if(!photo_used_only_by_its_person(refs, asset_key))
			{
				const auto drafts = drafts_using(refs, asset_key);
				const bool only_drafts =
				  !drafts.empty() && photo_used_only_by_its_person(live_references(refs), asset_key);
				auto* const kept =
				  add_paragraph(row, only_drafts ? "Their photo is used in a draft (" + text::join(drafts, "; ") +
				                                     "), so it will be kept."
				                                 : "Their photo is also used elsewhere, so it will be kept.");
				kept->setId(prefix + "-photo-kept-" + index_text);
				return {};
			}

			photo_choice choice;

			// Always rendered, ticked, never shown or hidden on changed():
			// a Save without JavaScript must honour it too. It acts only when
			// the Save changes the key (see detach_previous_photo). Its label
			// carries the row label hidden, for the reason given below.
			const auto  replace_id = prefix + "-replace-photo-" + index_text;
			auto        replace    = add_form_field(row, replace_id,
			                                        "Also delete their previous photo if you change it<span "
			                                                  "class=\"visually-hidden\"> (" +
			                                          row_label + ")</span>",
			                                        std::make_unique<ui::form_checkbox>(), false);
			auto* const help       = add_paragraph(
        row, "The previous photo stays in the image list's backups until a takedown purges them.", "field-help");
			help->setId(replace_id + "-help");
			// add_form_field already pointed aria-describedby at the error
			// element; both ids have to be listed or naming the help text
			// silently unnames the error.
			replace.control->setAttributeValue("aria-describedby", replace_id + "-help " + replace_id + "-error");
			choice.replace_box = dynamic_cast<Wt::WCheckBox*>(replace.control);
			choice.replace_box->setChecked(true);

			// Ticked, server-side: a takedown without JavaScript takes the
			// photo too unless someone unticks it.
			//
			// The visible copy is exactly "Also delete their photo"; the row
			// label follows it hidden, so every row's box has its own name.
			// add_form_field's label is XHTML (see form_field.cpp), and
			// row_label is this screen's own "staff row N", never a person's
			// name or anything else typed in, so the markup is ours alone.
			auto field =
			  add_form_field(row, prefix + "-delete-photo-" + index_text,
			                 "Also delete their photo<span class=\"visually-hidden\"> (" + row_label + ")</span>",
			                 std::make_unique<ui::form_checkbox>(), false);
			choice.delete_box = dynamic_cast<Wt::WCheckBox*>(field.control);
			choice.delete_box->setChecked(true);
			return choice;
		}

		people_editor_screen::photo_takedown people_editor_screen::detach_previous_photo(
		  media::manifest_document& document, const std::string& saved_key, const std::string& new_key,
		  bool with_photo, const std::string& offered_key)
		{
			if(!with_photo || saved_key == new_key)
			{
				return {};
			}
			return detach_person_photo(document, saved_key, offered_key);
		}

		std::string people_editor_screen::photo_change_refusal(bool with_photo, const std::string& new_key,
		                                                       const std::string& offered_key)
		{
			// Against the key the box was offered for: the fresh comparison
			// happens inside the mutation, and a Save that would delete
			// nothing there is refused here only if it looked as though it
			// would.
			if(!with_photo || new_key == offered_key)
			{
				return {};
			}
			return content_delete_refusal(m_users, m_session, m_on_signed_out, "saved");
		}

		std::string people_editor_screen::photo_change_confirmation(const photo_takedown& photo)
		{
			if(photo.path.has_value())
			{
				return "Saved. Their previous photo was deleted.";
			}
			if(photo.kept_changed)
			{
				return "Saved. Their photo had changed since this page loaded, so none was deleted.";
			}
			if(photo.kept_in_use)
			{
				return "Saved. Their previous photo is now also used elsewhere, so it was kept.";
			}
			if(!photo.kept_for_drafts.empty())
			{
				return "Saved. Their previous photo was kept because a draft uses it: " +
				       text::join(photo.kept_for_drafts, "; ") + ".";
			}
			return "Saved.";
		}

		void people_editor_screen::strip_from_copies(const std::string& key)
		{
			if(!m_ctx.drafts.strip_key_from_unsaved(key))
			{
				std::cerr << "people_editor: a removed photo's key could not be taken out of unsaved copies; they "
				             "will show it as Missing\n";
			}
		}

		void people_editor_screen::finish_photo_change(const apply_outcome& outcome, const photo_takedown& photo)
		{
			// Nothing saved, nothing detached from the file on disk: apply()
			// has already said why.
			if(!outcome.saved || !photo.path.has_value())
			{
				return;
			}
			strip_from_copies(photo.key);
			// The manifest first, the file second, as finish_takedown does,
			// and whatever the rescan said: the entry is gone from the file
			// on disk either way. No purge_backups(): see its declaration.
			std::string file_failure;
			const auto  fate = remove_unnamed_file(m_ctx, m_document, *photo.path, photo.key);
			if(fate == file_fate::failed)
			{
				file_failure = "Saved, but their previous photo's file could not be deleted. It is listed on the "
				               "dashboard under image files not in the image list; delete it there to finish removing "
				               "it.";
			}
			else if(fate == file_fate::shared)
			{
				// As in finish_takedown: still served from img/, so not
				// announced as deleted.
				const auto other = media::entry_naming(m_document, m_ctx.media_dir, *photo.path);
				file_failure     = "Saved, but their previous photo's file is also used by " +
				               (other.has_value() ? "the image " + *other : std::string{"another image"}) +
				               ", so it was kept. Delete or replace that image on /admin/media to finish removing it.";
			}
			if(file_failure.empty())
			{
				return;
			}
			// report() clears the live region's "Saved. Their previous photo
			// was deleted.", which this contradicts. After an incomplete
			// rescan apply() has already reported its own caveat, which this
			// replaces, so it is repeated.
			report(outcome.rescan_incomplete
			         ? file_failure + " The site's own copy could not be refreshed either, so the change may not "
			                          "appear there until the server is restarted."
			         : file_failure);
		}

		void people_editor_screen::save_alumni(std::size_t index, std::string identity_name, int identity_grad_year,
		                                       form_field name_field, form_field year_field,
		                                       Wt::WFormWidget* role_control, Wt::WFormWidget* note_control,
		                                       Wt::WFormWidget* asset_control, photo_place place,
		                                       Wt::WCheckBox* replace_box, std::string offered_key)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "saved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			// Read NOW: apply() rebuilds the screen, which deletes the box.
			const bool with_photo = replace_box != nullptr && replace_box->isChecked();

			clear_field_error(name_field);
			clear_field_error(year_field);

			const auto name = trim(name_field.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(name_field, "A name is required.");
				report("Not saved: a name is required.");
				return;
			}

			// Read as the Add form reads it: blank is no year, anything else
			// a whole number from 1900 to 2100, or refused rather than
			// ignored.
			const auto year = parse_grad_year(year_field.control->valueText().toUTF8());
			if(!year.has_value())
			{
				set_field_error(year_field, std::string{year_sentence});
				report(year_sentence);
				return;
			}
			const auto role      = trim(role_control->valueText().toUTF8());
			const auto note      = trim(note_control->valueText().toUTF8());
			const auto asset_key = trim(asset_control->valueText().toUTF8());
			const auto words     = photo_words(place, asset_key, [this](const std::string& s) { report(s); });
			if(!words.has_value())
			{
				return;
			}

			if(const auto refusal = photo_change_refusal(with_photo, asset_key, offered_key); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			photo_takedown photo;
			// Through the file removal too: see save_staff.
			const auto held    = m_manifest.hold_writes();
			m_saving_form      = "alumni-form-" + std::to_string(index);
			const auto outcome = apply(
			  [this, index, identity_name, identity_grad_year, name, grad_year = *year, role, note, asset_key,
			   with_photo, &offered_key, &photo, &words](media::manifest_document& document) -> bool {
				  switch(alumni_identity_check(m_document, document, index, identity_name, identity_grad_year))
				  {
				  case identity_check::ambiguous:
					  report(alumni_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report(identity_mismatch_message("nothing was saved"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  auto& person = document.alumni[index];
				  // See save_staff: before the new key is written.
				  photo            = detach_previous_photo(document, person.asset_key, asset_key, with_photo, offered_key);
				  person.name      = name;
				  person.grad_year = grad_year;
				  person.team_role = role;
				  person.note      = note;
				  person.asset_key = asset_key;
				  person.words     = *words;
				  return true;
			  },
			  [&photo] { return photo_change_confirmation(photo); });
			m_saving_form.clear();

			finish_photo_change(outcome, photo);
		}

		void people_editor_screen::set_alumni_published(std::size_t index, std::string identity_name,
		                                                int identity_grad_year, bool published)
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "changed"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			apply(
			  [this, index, identity_name, identity_grad_year, published](media::manifest_document& document) -> bool {
				  switch(alumni_identity_check(m_document, document, index, identity_name, identity_grad_year))
				  {
				  case identity_check::ambiguous:
					  report(alumni_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report(identity_mismatch_message("nothing changed"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  document.alumni[index].published = published;
				  return true;
			  },
			  [published] {
				  return published ? std::string{"Published. They are visible on the site again."}
				                   : std::string{"Unpublished. They are hidden from the site, but still listed here."};
			  });
		}

		void people_editor_screen::delete_alumni(std::size_t index, std::string identity_name, int identity_grad_year,
		                                         bool with_photo, std::string offered_key)
		{
			// See delete_staff's comment on this same guard — same
			// purge_backups() in finish_takedown, same absence of any undo.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out, "removed");
			   !refusal.empty())
			{
				// The live region is cleared first: an EARLIER press on this
				// same screen may have left "Removed. Their details are gone
				// from the site and from every backup." sitting there, and a
				// refusal rendered beside it reads as though the takedown both
				// worked and did not. report() below does the clearing.
				build();
				report(refusal);
				return;
			}

			photo_takedown photo;
			// Through the file removal too: see save_staff.
			const auto held    = m_manifest.hold_writes();
			const auto outcome = apply(
			  [this, index, identity_name, identity_grad_year, with_photo, &offered_key,
			   &photo](media::manifest_document& document) -> bool {
				  // See delete_staff's comment: a mismatch here is refused, never
				  // treated as an already-completed delete.
				  switch(alumni_identity_check(m_document, document, index, identity_name, identity_grad_year))
				  {
				  case identity_check::ambiguous:
					  report(alumni_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report(identity_mismatch_message("nothing was removed"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  if(with_photo)
				  {
					  photo = detach_person_photo(document, document.alumni[index].asset_key, offered_key);
				  }
				  document.alumni.erase(document.alumni.begin() + static_cast<std::ptrdiff_t>(index));
				  return true;
			  },
			  [&identity_name, &photo] { return takedown_confirmation(identity_name, photo); });

			// See finish_takedown, shared with delete_staff.
			finish_takedown(outcome, identity_name, photo);
		}

		template<class Mutate, class Confirm>
		people_editor_screen::apply_outcome people_editor_screen::apply(Mutate mutate, Confirm confirm)
		{
			// From the load to the save: see manifest_writer::hold_writes.
			const auto held   = m_manifest.hold_writes();
			auto       loaded = m_manifest.load();
			if(!loaded.errors.empty())
			{
				// The same failure save() can hit below (unreadable_on_disk),
				// just caught one call earlier: the file went bad sometime
				// between this screen's last render and this click.
				report_needs_hand_repair(loaded.errors);
				return {};
			}

			if(!mutate(loaded.document))
			{
				// mutate() has already reported why, honestly. Refresh from
				// what was just read so the screen matches reality without
				// writing anything: there is nothing honest to save.
				m_document = std::move(loaded.document);
				// An Add page holds only its form, with the typing the refusal
				// keeps: nothing on it to refresh.
				if(m_view == people_view::list)
				{
					build();
				}
				return {};
			}

			const auto result = m_manifest.save(loaded.document, loaded.on_disk_text);
			if(!result.ok)
			{
				// Three distinct refusals, three distinct next steps —
				// collapsing them into one string would leave a coach
				// guessing which one applies.
				if(result.unreadable_on_disk)
				{
					report_needs_hand_repair(result.errors);
				}
				else if(result.changed_on_disk)
				{
					report("The manifest changed on disk since this screen loaded it — someone edited it by hand, "
					       "or in another window. Nothing was saved. Reload this screen to see the current file "
					       "and make the change again.");
				}
				else
				{
					const auto joined = text::join(result.errors, " ");
					report("The change was refused: " + joined);
				}
				return {};
			}

			m_document = std::move(loaded.document);
			// The write is a fact regardless of what follows: `saved` is
			// true here even when the rescan below came back incomplete,
			// because the manifest itself really was rewritten. But
			// `confirm()`'s wording assumes the whole thing worked, and for
			// a rename that is not safe to say: scan()'s reconciliation
			// upserts the new row unconditionally but only PRUNES on a
			// clean rescan, and a rename is a delete of the old row plus an
			// insert of the new one — so an incomplete rescan here can
			// leave the old name live on the site right alongside the new
			// one while this announces "Saved." Mirrors
			// media_editor_screen::apply()'s identical branch. Publish/
			// unpublish does not strictly need this (it changes no
			// identity, so there is nothing for a skipped prune to leave
			// behind) but goes through the same shared function and gets
			// the same honest caveat rather than a claim this code cannot
			// back up.
			//
			// delete_staff/delete_alumni check result.rescan_incomplete
			// themselves, immediately after this returns, and call report()
			// again with the more specific takedown-incomplete wording —
			// deliberately the same call this branch makes, so that is a
			// plain overwrite of the message below, not a second message
			// stacked on top of it.
			if(result.rescan_incomplete)
			{
				report("Saved, but the site's own copy could not be refreshed, so it may not appear there "
				       "until the server is restarted.");
			}
			else
			{
				announce(confirm());
			}
			m_saved_form = m_saving_form;
			build();
			m_saved_form.clear();
			return apply_outcome{true, result.rescan_incomplete};
		}
	} // namespace

	std::unique_ptr<Wt::WWidget> make_people_editor(const render_context& ctx, people_view view)
	{
		return std::make_unique<people_editor_screen>(ctx, view);
	}
} // namespace admin
