#include "people_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WEnvironment.h>
#include <Wt/WFormWidget.h>
#include <Wt/WLabel.h>
#include <Wt/WLineEdit.h>
#include <Wt/WText.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <functional>
#include <memory>
#include <iostream>
#include <map>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/draft_checks.hpp"
#include "admin/draft_worklists.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_anchors.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "admin/media_worklist.hpp"
#include "admin/people_cards.hpp"
#include "admin/people_order.hpp"
#include "admin/photo_choices.hpp"
#include "admin/picture_url.hpp"
#include "admin/placed_image_field.hpp"
#include "admin/revocation.hpp"
#include "media/media_store.hpp"
#include "text.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/dirty_form.hpp"
#include "widgets/focus.hpp"
#include "widgets/form_field.hpp"
#include "widgets/form_checkbox.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/page_link.hpp"
#include "widgets/form_switch.hpp"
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

		// A person's own page, by their index in the manifest's array.
		std::string person_path(person_kind kind, std::size_t index)
		{
			return "/admin/media/people/" + std::string{kind_text(kind)} + "/" + std::to_string(index);
		}

		// The person a page or the popup is for: their index and the
		// identity it was drawn with ((name, role) for a coach, (name,
		// grad_year) for an alumnus; the other field unused), which every
		// write checks again on a fresh read (people_editor.hpp).
		struct person_ref
		{
			person_kind kind{person_kind::staff};
			std::size_t index{0};
			std::string name;
			std::string role;
			int         grad_year{0};
		};

		// Whether `document` still holds `ref` at its index.
		bool holds(const media::manifest_document& document, const person_ref& ref)
		{
			if(ref.kind == person_kind::staff)
			{
				return ref.index < document.staff.size() && document.staff[ref.index].name == ref.name &&
				       document.staff[ref.index].role == ref.role;
			}
			return ref.index < document.alumni.size() && document.alumni[ref.index].name == ref.name &&
			       document.alumni[ref.index].grad_year == ref.grad_year;
		}

		person_ref ref_of(const media::manifest_document& document, person_kind kind, std::size_t index)
		{
			if(kind == person_kind::staff)
			{
				const auto& person = document.staff[index];
				return {.kind = kind, .index = index, .name = person.name, .role = person.role, .grad_year = 0};
			}
			const auto& person = document.alumni[index];
			return {.kind = kind, .index = index, .name = person.name, .role = {}, .grad_year = person.grad_year};
		}

		// A grid's id: people-staff-grid, or people-alumni-grid-<year|none>.
		std::string people_grid_id(person_kind kind, int grad_year)
		{
			if(kind == person_kind::staff)
			{
				return "people-staff-grid";
			}
			return "people-alumni-grid-" + (grad_year == 0 ? std::string{"none"} : std::to_string(grad_year));
		}

		// The people grid `grid_id` holds in `document`, in the order it is
		// drawn (people_order.hpp); empty for a grid it has no card in.
		std::vector<person_ref> grid_refs(const media::manifest_document& document, const std::string& grid_id)
		{
			std::vector<person_ref> refs;
			if(grid_id == people_grid_id(person_kind::staff, 0))
			{
				for(const auto i: staff_order(document.staff))
				{
					refs.push_back(ref_of(document, person_kind::staff, i));
				}
				return refs;
			}
			for(const auto& group: alumni_groups(document.alumni))
			{
				if(people_grid_id(person_kind::alumni, group.grad_year) != grid_id)
				{
					continue;
				}
				for(const auto i: group.indices)
				{
					refs.push_back(ref_of(document, person_kind::alumni, i));
				}
			}
			return refs;
		}

		// Where `ref` stands: its position in the staff order or in its
		// year's group, the group's size, and the sentence saying so.
		struct person_position
		{
			std::size_t position{0};
			std::size_t count{0};
			std::string sentence;
		};

		person_position position_of(const media::manifest_document& document, const person_ref& ref)
		{
			person_position          where;
			std::vector<std::string> names;
			if(ref.kind == person_kind::staff)
			{
				const auto order = staff_order(document.staff);
				for(std::size_t i = 0; i < order.size(); ++i)
				{
					names.push_back(document.staff[order[i]].name);
					if(order[i] == ref.index)
					{
						where.position = i;
					}
				}
				where.count    = names.size();
				where.sentence = staff_position_sentence(names, where.position);
				return where;
			}
			for(const auto& group: alumni_groups(document.alumni))
			{
				if(std::ranges::find(group.indices, ref.index) == group.indices.end())
				{
					continue;
				}
				for(std::size_t i = 0; i < group.indices.size(); ++i)
				{
					names.push_back(document.alumni[group.indices[i]].name);
					if(group.indices[i] == ref.index)
					{
						where.position = i;
					}
				}
				where.count    = names.size();
				where.sentence = alumni_position_sentence(names, where.position, group.grad_year);
			}
			return where;
		}

		std::string position_announcement(std::size_t position, std::size_t count)
		{
			return "Position " + std::to_string(position + 1) + " of " + std::to_string(count) + ".";
		}

		constexpr std::string_view page_stale_sentence = "This list changed since the page was opened.";
		constexpr std::string_view popup_stale_move_sentence =
		  "This list changed since it was shown. Nothing was moved.";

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

		// One ticked choice in a photo question: the box with a <label for>
		// beside it (never a WCheckBox given text, which would put the id on
		// a wrapping label), and its hint, when it has one, describing it.
		// A ui::form_checkbox, so a post without JavaScript that leaves it
		// out reads as unticked.
		ui::form_checkbox* add_question_box(Wt::WContainerWidget* parent, const std::string& id,
		                                    const std::string& label_text, const std::string& hint)
		{
			auto* const row = parent->addNew<Wt::WContainerWidget>();
			row->setStyleClass("field field-checkbox");
			auto* const box = row->addNew<ui::form_checkbox>();
			box->setId(id);
			box->setChecked(true);
			auto* const label = row->addNew<Wt::WLabel>();
			ui::set_plain_text(label, label_text);
			label->setWordWrap(true);
			label->setBuddy(box);
			if(!hint.empty())
			{
				ui::add_paragraph(row, hint, "field-help")->setId(id + "-hint");
				box->setAttributeValue("aria-describedby", Wt::WString::fromUTF8(id + "-hint"));
			}
			return box;
		}

		constexpr std::string_view previous_photo_hint =
		  "The previous photo stays in the image list's backups until a takedown purges them.";

		class people_editor_screen: public admin_shell
		{
		public:
			people_editor_screen(const render_context& ctx, people_view view, std::size_t index);

		private:
			void build();
			void build_staff();
			void build_alumni();

			// A person's own page (no JavaScript): the person heading, the
			// person, Back to people; only the way back once the person
			// the page was opened for is no longer at its index.
			void build_person_page();
			// One person's whole editor, for m_open: the Position block,
			// then the form (the fields, the photo choice, Save, Publish
			// or Unpublish, Delete…). The page draws it; the popup is its
			// second caller. Every press acts on m_open as it stands then.
			void draw_person(Wt::WContainerWidget* body);
			// "Position 3 of 7 — …" and First / Move earlier / Move later
			// / Last, disabled where they cannot move.
			void draw_position(Wt::WContainerWidget* body);
			// A Position block's press: one manifest save, the identity
			// checked on a fresh read first.
			void move_person(move_to move, const std::string& pressed_id);
			// A drag's drop (people_drop_bridge): the card at `from` in the
			// grid `grid_id` as last drawn (m_drawn) taken to `to`, in one
			// manifest save, refused only when the person or the people drawn
			// either side of `to` are gone from that grid on a fresh read, or
			// swapped (people_order.hpp's place_drop).
			void drop_person(const std::string& grid_id, int from, int to, int build);
			// A card's press: the person popup, filled for the person at
			// `index` as the grid was drawn.
			void open_person(person_kind kind, std::size_t index);
			// The popup's contents for m_open: title, summary and its note,
			// the person. `refill` (after a write in the open popup) redraws
			// only the person, below the summary and its note, which stay: a
			// live region that arrives holding its words is often not read, so
			// what the write said is said in the region that was already there.
			void fill_person_popup(bool refill = false);
			// The cards: one per person, named and pictured.
			person_card card_for(person_kind kind, std::size_t index, const std::string& accessible_name) const;
			// While the person popup is open on the list, what a press
			// says is said there: the screen's summary is behind it.
			bool popup_active() const
			{
				return m_person_dialog != nullptr && m_person_dialog->is_open() && m_view == people_view::list;
			}
			void report(std::string_view message)
			{
				// A refusal of the On the site switch is said without moving
				// the focus: report() would send it to the summary on a later
				// timer, over the switch's own refocus.
				if(popup_active())
				{
					m_said       = std::string{message};
					m_said_alert = true;
					if(m_keep_focus)
					{
						m_person_status.alert(message);
						return;
					}
					m_person_status.report(message);
					return;
				}
				if(m_keep_focus)
				{
					status().alert(message);
					return;
				}
				admin_shell::report(message);
			}
			// A refusal because the person the popup shows is no longer the
			// one at their index (another tab reordered, added or removed
			// people): apply() then ends the popup rather than leave it on
			// someone it can no longer act on.
			void report_stale(std::string_view message)
			{
				// The popup ends: the summary takes the focus.
				m_keep_focus = false;
				m_stale      = std::string{message};
				report(message);
			}
			// Closes the popup, if open, and says `message` on the screen,
			// the focus on its summary: never on a card found by an index
			// that may now name someone else.
			void end_popup_with(std::string_view message);
			void announce(std::string_view message, std::string_view note = {})
			{
				if(popup_active())
				{
					m_said       = std::string{message};
					m_said_note  = std::string{note};
					m_said_alert = false;
					m_person_status.announce(message, note);
					return;
				}
				admin_shell::announce(message, note);
			}
			// After a write from a person's page: to their new address
			// when their index changed, saying `notice` and focusing
			// `focus` there; else the focus put back on `focus` here.
			// In the popup: a move refreshes the Position block only (the
			// typing kept), a save or publish refills it for the person
			// where the write left them.
			void after_person_write(const std::string& notice, const std::string& focus, bool move = false);
			// To another address in this session, carrying a notice and the
			// focus (after_add's pattern). This screen is retired by it.
			void go_to(const std::string& path, const std::string& notice, const std::string& focus);
			// The focus on `id` (or, when it is gone or disabled, the
			// position sentence): autofocus for the plain page's post,
			// focus_in_place with scripts.
			void refocus(const std::string& id);
			// The refusal for a row no longer where the screen showed it:
			// the page's own sentence, else the screen's.
			std::string mismatch_message(const std::string& outcome, bool move = false) const;
			bool        person_page() const
			{
				return m_view == people_view::staff_person || m_view == people_view::alumni_person;
			}

			// One person's fields, from Name through the photo's words: a
			// row's (with_order: its Order field) and the Add form's, so the
			// two ask the same questions. `form_id` is the form the picker
			// marks and the key's change re-checks.
			// `uploaded`, for a person's own form: told every key the Photo
			// field takes from an upload through its picker, for the Save
			// question's chain (a library pick or a typed key is never
			// offered for deletion). The Add form passes none.
			staff_controls  add_staff_fields(Wt::WContainerWidget* form, const person_naming& naming,
			                                 const staff_entry& person, const std::string& form_id,
			                                 std::function<void(const std::string&)> uploaded = {});
			alumni_controls add_alumni_fields(Wt::WContainerWidget* form, const person_naming& naming,
			                                  const alumni_entry& person, const std::string& form_id,
			                                  std::function<void(const std::string&)> uploaded = {});

			// identity_name/identity_role and identity_name/identity_grad_year
			// below are the row's identity captured at render time — see the
			// class-level comment and staff_identity_check()/
			// alumni_identity_check() above.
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

			// What a Save's question was answered with: the previous photo to
			// delete (its key as the question named it, empty for none) and the
			// replaced ones ticked.
			struct photo_deletes
			{
				std::string              previous;
				std::vector<std::string> replaced;

				bool any() const { return !previous.empty() || !replaced.empty(); }
			};
			// Asks the Save question for `choices` about the person `name`.
			using save_asker = std::function<void(const photo_save_choices& choices, const std::string& name)>;

			// A Save: the checks, then, unless `decided` (the question's
			// answer), the question when any photo could go (`ask`), and
			// nothing written until it is answered; else the write.
			void save_staff(std::size_t index, std::string identity_name, std::string identity_role,
			                form_field name_field, Wt::WFormWidget* role_control, Wt::WFormWidget* email_control,
			                Wt::WFormWidget* asset_control, photo_place place, std::optional<photo_deletes> decided,
			                const save_asker& ask);
			void set_staff_published(std::size_t index, std::string identity_name, std::string identity_role,
			                         bool published);
			// `with_photo` and `offered_key`: whether the Delete question's
			// "Also delete their photo" box was ticked at its Delete, and the
			// photo key it was asked about (the person's as the screen showed
			// them). True when the person is gone and the takedown left nothing
			// undone.
			bool delete_staff(std::size_t index, std::string identity_name, std::string identity_role, bool with_photo,
			                  std::string offered_key);

			void save_alumni(std::size_t index, std::string identity_name, int identity_grad_year, form_field name_field,
			                 form_field year_field, Wt::WFormWidget* role_control, Wt::WFormWidget* note_control,
			                 Wt::WFormWidget* asset_control, photo_place place, std::optional<photo_deletes> decided,
			                 const save_asker& ask);

			// The form's Save, as pressed (`decided` empty) or as its question
			// answered: then, when it wrote, the chain ends and the person is
			// redrawn where the write left them. `save` is the form's own.
			using form_save = std::function<void(std::optional<photo_deletes>, const save_asker&)>;
			void run_save(const form_save& save, const std::string& kind, Wt::WContainerWidget* form,
			              Wt::WContainerWidget* actions, Wt::WPushButton* opener, std::optional<photo_deletes> decided);
			// The Save question: "Save <name>'s changes?", a ticked box per
			// choice, Cancel then Save; in the screen's popup with JavaScript,
			// in place of the form's buttons without it (the same ids).
			// `answer` gets what the boxes said at the Save.
			void ask_save_photos(Wt::WContainerWidget* form, Wt::WContainerWidget* actions, Wt::WPushButton* opener,
			                     const photo_save_choices& choices, const std::string& name,
			                     std::function<void(photo_deletes)> answer);
			// The question's choices for a Save from `saved_key` to `new_key`,
			// against a fresh read: the chain since the person was opened.
			photo_save_choices save_choices(const std::string& saved_key, const std::string& new_key);
			// Whether Delete offers "Also delete their photo" for `key`: listed,
			// and used by nothing but the person, on a fresh read.
			bool delete_offers_photo(const std::string& key);
			// The keys uploaded into the person's Photo field through its
			// picker since their popup or page was opened (or their last
			// save), in order. A new screen, and so an empty chain, for every
			// navigation (render_admin_screen); a page without JavaScript
			// never adds to it, having no picker.
			std::vector<std::string> m_chain;
			void                     remember_key(const std::string& key);
			void set_alumni_published(std::size_t index, std::string identity_name, int identity_grad_year,
			                          bool published);
			bool delete_alumni(std::size_t index, std::string identity_name, int identity_grad_year, bool with_photo,
			                   std::string offered_key);

			// A row's Delete asks first: "Delete <name>?", in the screen's
			// confirmation popup with JavaScript, and in place of the row's
			// buttons without it (same ids: `<prefix>-delete-confirm-<i>`).
			// With `offer_photo`, the question holds "Also delete their photo"
			// (`person-delete-photo`), ticked. Nothing is removed until its
			// Delete; `perform` gets whether that box was ticked then. `staff`
			// names the section whose heading takes the focus once the row is
			// gone.
			void ask_delete(Wt::WContainerWidget* row, Wt::WContainerWidget* actions, Wt::WPushButton* opener,
			                const std::string& confirm_id, const std::string& name, bool offer_photo, bool staff,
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

			// The "used elsewhere" sentence on a person's form, when something
			// else names their photo, so Save and Delete will keep it; nothing
			// when the photo is theirs alone, they have none, or it names no
			// image-list entry. Decided against m_built_refs, as the screen is
			// built; the questions are decided fresh, at the press.
			void add_photo_kept_note(Wt::WContainerWidget* row, const std::string& prefix, const std::string& index_text,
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
			// copy and every draft's album base too (strip_deleted_key),
			// logged when it could not be.
			void strip_from_copies(const std::string& key);

			// What both takedowns do once apply() has returned. True when
			// nothing was left undone (no report made).
			bool finish_takedown(const apply_outcome& outcome, const std::string& name, const photo_takedown& photo);

			// What a Save or a Delete says: the confirmation (a toast), and
			// what it could not do as asked, kept in place
			// (status_region::announce's note).
			struct confirmation
			{
				std::string said;
				std::string note;
			};
			// The confirmation a takedown announces, from what it did with the
			// photo.
			static confirmation takedown_confirmation(const std::string& name, const photo_takedown& photo);

			// Inside a Save's mutation, on the freshly loaded row, BEFORE the
			// new key is written to it: the previous photo detached by
			// detach_person_photo's rules when the question's box was ticked
			// and the key is changing (to another key or to none). A Save that
			// keeps the key does nothing here, ticked or not.
			photo_takedown detach_previous_photo(media::manifest_document& document, const std::string& saved_key,
			                                     const std::string& new_key, bool with_photo,
			                                     const std::string& offered_key);

			// A photo uploaded into the person's field and replaced before saving: as
			// detach_person_photo, expecting no use at all (nothing saved
			// names it), in the same save.
			photo_takedown detach_unused_photo(media::manifest_document& document, const std::string& key);

			// What a Save did with photos: the previous one, and each replaced.
			struct photo_change
			{
				photo_takedown              previous;
				std::vector<photo_takedown> replaced;
			};

			// A Save's photo deletes inside its mutation, before the new key is
			// written: `saved_key` is the fresh row's.
			photo_change detach_changed_photos(media::manifest_document& document, const std::string& saved_key,
			                                   const std::string& new_key, const std::optional<photo_deletes>& decided);

			// What a Save that deleted photos does once apply() has returned:
			// each photo's file, and a report when one could not go. No backup
			// purge — this is an edit, not a takedown, and the backups keep the
			// old entries as they do for any edit.
			void finish_photo_change(const apply_outcome& outcome, const photo_change& change);

			// The confirmation a Save announces, from what it did with the
			// photos.
			static confirmation photo_change_confirmation(const photo_change& change);

			// The refusal for a Save whose answer would delete a photo, by a
			// session that may no longer delete: empty when the Save may go
			// ahead. A Save that deletes nothing is not checked.
			std::string photo_change_refusal(const std::optional<photo_deletes>& decided);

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
			// The list, one of the Add pages, or a person's page without
			// JavaScript.
			people_view m_view{people_view::list};
			// The person a page (or the popup) is drawn for, moved by a
			// saved write to where that write left them: set inside a
			// mutation as m_next_open, taken by apply() only once the save
			// has happened.
			std::optional<person_ref> m_open;
			std::optional<person_ref> m_next_open;
			// The index a person's page was opened at, to tell whether a
			// write moved them to another address.
			std::size_t m_page_index{0};
			// What apply() last announced, for a notice carried to another
			// address.
			std::string m_last_announced;
			// ...and what it kept in place with it (confirmation::note).
			std::string m_last_note;
			// What the popup's status last said, so a close that follows can
			// say it again on the screen; and a refusal that makes the
			// popup's person stale (report_stale).
			std::string                m_said;
			std::string                m_said_note;
			bool                       m_said_alert = false;
			std::optional<std::string> m_stale;
			// Set while the On the site switch's press runs: a refusal is said
			// as an alert, and the switch keeps the focus.
			bool m_keep_focus{false};
			// Set by go_to: this screen is retired, so nothing more of it
			// may touch the response.
			bool m_navigated{false};
			// The person popup, outside m_host (built once, refilled per
			// person), its own summary and live region, and the Position
			// block's holder, refreshed alone after a move.
			ui::modal_dialog*     m_person_dialog{nullptr};
			status_region         m_person_status;
			Wt::WContainerWidget* m_position_holder{nullptr};
			// Counts the saves apply() made, so a press can tell whether
			// it wrote anything.
			unsigned m_writes{0};
			// render_context::carry_notice, for an Add page's way back.
			std::function<void(carried_notice)> m_carry_notice;
			// An answered in-place question (no JavaScript), kept until the
			// next one: its own button's click is what removed it.
			std::unique_ptr<Wt::WWidget> m_retired_question;
			// The closed person popup's contents, released at the next fill.
			std::unique_ptr<Wt::WWidget> m_retired_person;
			// The open popup's person, below its summary and note: redrawn by a
			// refill, the one it replaced kept until the next fill (the press
			// that refilled it came from inside it).
			Wt::WContainerWidget*        m_person_body{nullptr};
			std::unique_ptr<Wt::WWidget> m_retired_body;
			// The two section headings, rebuilt with m_host: where focus goes
			// once a deleted person's row has gone with its opener.
			Wt::WWidget* m_staff_heading{nullptr};
			Wt::WWidget* m_alumni_heading{nullptr};
			// Counts build()s, so an answer can tell whether its outcome
			// rebuilt the rows (and with them its in-place question).
			unsigned m_build_serial{0};
			// Each grid as the last build drew it, by grid id: what a drop's
			// indexes are read against.
			std::map<std::string, std::vector<person_ref>> m_drawn;
			// Every image reference on the site as this screen was last built,
			// for add_photo_kept_note. Never what a delete acts on.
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

		people_editor_screen::people_editor_screen(const render_context& ctx, people_view view, std::size_t index):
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

			m_host              = body()->addNew<Wt::WContainerWidget>();
			m_picker            = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			m_confirm           = body()->addNew<ui::confirm_popup>("people-confirm");
			m_staff_add_dialog  = body()->addNew<ui::modal_dialog>("staff-add-dialog", "Add a coach");
			m_alumni_add_dialog = body()->addNew<ui::modal_dialog>("alumni-add-dialog", "Add an alumnus");
			m_person_dialog     = body()->addNew<ui::modal_dialog>("person-dialog", "Person");
			body()->addNew<people_drop_bridge>()->dropped().connect(
			  this, [this](const std::string& grid_id, int from, int to, int build) {
				  drop_person(grid_id, from, to, build);
			  });
			// A closed popup is for nobody: what a press says goes back to
			// the screen, and it holds no one's details. Retired, never
			// destroyed: a close can come from a button inside it (Delete).
			m_person_dialog->closed().connect(this, [this] {
				if(m_view != people_view::list)
				{
					return;
				}
				m_open.reset();
				m_position_holder = nullptr;
				m_person_body     = nullptr;
				if(auto* const content = m_person_dialog->content(); content->count() > 0)
				{
					m_retired_person = content->removeWidget(content->widget(0));
				}
			});
			m_view         = view;
			m_carry_notice = ctx.carry_notice;
			m_page_index   = index;
			if(person_page() && m_load_errors.empty())
			{
				// make_people_editor has checked the index is in range.
				m_open = ref_of(m_document, m_view == people_view::staff_person ? person_kind::staff : person_kind::alumni,
				                index);
			}
			build();

			// An Add page without JavaScript came back here, or a person's
			// page moved to a new address: say what happened, and put the
			// focus where it was carried.
			if((m_view == people_view::list || person_page()) && !ctx.carried_notice.empty())
			{
				announce(ctx.carried_notice, ctx.carried_note);
				if(auto* const target = m_host->findById(ctx.carried_focus);
				   target != nullptr && !ctx.carried_focus.empty())
				{
					// The page is plain HTML here, where setFocus writes
					// nothing: autofocus is what the browser reads on load. A
					// heading (after a takedown) takes it only when focusable.
					if(dynamic_cast<Wt::WFormWidget*>(target) == nullptr && dynamic_cast<Wt::WAnchor*>(target) == nullptr)
					{
						target->setAttributeValue("tabindex", "-1");
					}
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

		void people_editor_screen::end_popup_with(std::string_view message)
		{
			if(popup_active())
			{
				if(auto* const summary = findById("people-editor-summary"); summary != nullptr)
				{
					m_person_dialog->return_focus_to(*summary);
				}
				m_person_dialog->close();
			}
			build();
			admin_shell::report(message);
		}

		void people_editor_screen::build()
		{
			m_host->clear();
			m_drawn.clear();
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

			if(person_page())
			{
				build_person_page();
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

			// The popup's way back is the card of whoever it is for, as
			// this build drew it.
			if(popup_active() && m_open.has_value())
			{
				if(auto* const card =
				     m_host->findById(person_card_anchor(m_open->kind == person_kind::staff, m_open->index));
				   card != nullptr)
				{
					m_person_dialog->return_focus_to(*card);
				}
			}
		}

		void people_editor_screen::build_staff()
		{
			m_staff_heading = add_heading(m_host, "h2", "Staff");
			m_staff_heading->setId("people-staff-heading");

			// Drawn by ordinal, then name, as the public Staff section is
			// (people_order.hpp); each card keeps its stored index.
			const auto order = staff_order(m_document.staff);
			if(order.empty())
			{
				add_paragraph(m_host, "No coaches yet.")->setId("people-staff-empty");
			}
			else
			{
				std::vector<person_card> cards;
				for(std::size_t position = 0; position < order.size(); ++position)
				{
					const auto i = order[position];
					cards.push_back(card_for(person_kind::staff, i,
					                         m_document.staff[i].name + ", position " + std::to_string(position + 1) +
					                           " of " + std::to_string(order.size())));
				}
				m_drawn[people_grid_id(person_kind::staff, 0)] =
				  grid_refs(m_document, people_grid_id(person_kind::staff, 0));
				add_people_grid(
				  m_host, "people-staff-grid", cards,
				  [this](std::size_t index) { open_person(person_kind::staff, index); }, m_build_serial);
			}

			add_add_control(person_kind::staff);
		}

		void people_editor_screen::build_alumni()
		{
			m_alumni_heading = add_heading(m_host, "h2", "Alumni");
			m_alumni_heading->setId("people-alumni-heading");

			// A heading and a grid per graduation year, newest first, no
			// year last, as the public Alumni section draws them
			// (people_order.hpp); each card keeps its stored index.
			const auto groups = alumni_groups(m_document.alumni);
			if(groups.empty())
			{
				add_paragraph(m_host, "No alumni yet.")->setId("people-alumni-empty");
			}
			for(const auto& group: groups)
			{
				const auto year_id = group.grad_year == 0 ? std::string{"none"} : std::to_string(group.grad_year);
				add_heading(m_host, "h3", alumni_group_label(group.grad_year))->setId("people-alumni-year-" + year_id);
				std::vector<person_card> cards;
				for(const auto i: group.indices)
				{
					const auto& person = m_document.alumni[i];
					cards.push_back(
					  card_for(person_kind::alumni, i,
					           person.name + (person.grad_year == 0 ? std::string{", no year"}
					                                                : ", Class of " + std::to_string(person.grad_year))));
				}
				const auto grid_id = people_grid_id(person_kind::alumni, group.grad_year);
				m_drawn[grid_id]   = grid_refs(m_document, grid_id);
				add_people_grid(
				  m_host, grid_id, cards, [this](std::size_t index) { open_person(person_kind::alumni, index); },
				  m_build_serial);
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
				  std::make_shared<staff_controls>(add_staff_fields(form, naming, staff_entry{}, form_id));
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
          // Every alumni write groups the array first (people_order.hpp).
          group_alumni(document.alumni);
          const auto at = alumni_insert_at(document.alumni, grad_year);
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
					m_carry_notice({.text     = added_sentence(name),
					                .focus_id = person_card_anchor(kind == person_kind::staff, outcome.index),
					                .note     = {}});
				}
				auto* const app = Wt::WApplication::instance();
				app->setInternalPath("/admin/media/people", false);
				app->internalPathChanged().emit(app->internalPath());
				return;
			}
			auto* const dialog = kind == person_kind::staff ? m_staff_add_dialog : m_alumni_add_dialog;
			if(outcome.what == result::added)
			{
				if(auto* const card = m_host->findById(person_card_anchor(kind == person_kind::staff, outcome.index));
				   card != nullptr)
				{
					dialog->return_focus_to(*card);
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
		                                                      std::function<void(const std::string&)> uploaded)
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

			// No Order: a coach's place is set by the Position block's
			// moves and by dragging their card, never typed.

			// The coach's photo, exactly as an alumnus's: the key, the picker
			// beside it, and the preview that comes with it.
			c.asset =
			  add_form_field(form, naming.id("asset"), naming.label("Photo"), std::make_unique<Wt::WLineEdit>(), false);
			c.asset.control->setValueText(Wt::WString::fromUTF8(person.asset_key));
			// An upload through the picker (which puts the key in the field
			// first) is what the chain hears.
			add_choose_image_button(
			  form, *m_picker, m_ctx, c.asset, naming.label("Photo"),
			  [this](const std::string& message, const std::string& note) { announce(message, note); }, std::nullopt,
			  [form_id] { ui::mark_changed(form_id); }, uploaded);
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
		                                                        const alumni_entry& person, const std::string& form_id,
		                                                        std::function<void(const std::string&)> uploaded)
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
			  [this](const std::string& message, const std::string& note) { announce(message, note); }, std::nullopt,
			  [form_id] { ui::mark_changed(form_id); }, uploaded);
			c.place = add_photo_place(form, naming.photo_prefix(), c.asset.control, person.asset_key, person.words);
			c.asset.control->changed().connect(this, [form_id] { ui::recheck_dirty(form_id); });
			return c;
		}

		void people_editor_screen::save_staff(std::size_t index, std::string identity_name, std::string identity_role,
		                                      form_field name_field, Wt::WFormWidget* role_control,
		                                      Wt::WFormWidget* email_control, Wt::WFormWidget* asset_control,
		                                      photo_place place, std::optional<photo_deletes> decided,
		                                      const save_asker& ask)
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
			clear_field_error(name_field);

			const auto name = trim(name_field.control->valueText().toUTF8());
			if(name.empty())
			{
				set_field_error(name_field, "A name is required.");
				report("Not saved: a name is required.");
				return;
			}

			const auto role      = trim(role_control->valueText().toUTF8());
			const auto email     = trim(email_control->valueText().toUTF8());
			const auto asset_key = trim(asset_control->valueText().toUTF8());
			const auto words     = photo_words(place, asset_key, [this](const std::string& s) { report(s); });
			if(!words.has_value())
			{
				return;
			}

			// Asked first when a photo could go; the answer runs every check
			// above again before it writes.
			if(!decided.has_value())
			{
				const auto saved = index < m_document.staff.size() ? m_document.staff[index].asset_key : std::string{};
				if(const auto choices = save_choices(saved, asset_key); choices.any())
				{
					ask(choices, std::string{name});
					return;
				}
			}

			if(const auto refusal = photo_change_refusal(decided); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			photo_change change;
			// Held through apply() AND the photo's file removal after it
			// (recursive, so apply's own hold nests). Released between them,
			// an upload under the freed key could publish img/<same file>
			// before remove_unnamed_file ran, checked against this screen's
			// copy of the manifest, and deleted the new upload's file.
			const auto held    = m_manifest.hold_writes();
			bool       listed  = false;
			m_saving_form      = "staff-form-" + std::to_string(index);
			const auto outcome = apply(
			  [this, index, identity_name, identity_role, name, role, email, asset_key, &decided, &change, &words,
			   &listed](media::manifest_document& document) -> bool {
				  switch(staff_identity_check(m_document, document, index, identity_name, identity_role))
				  {
				  case identity_check::ambiguous:
					  report_stale(staff_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  // Someone else's edit moved or removed this row between this
					  // screen's render and this click — checked by identity, not
					  // merely by whether the index is still in range, because an
					  // in-range index can just as easily now belong to a
					  // different person.
					  report_stale(mismatch_message("nothing was saved"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  auto& person = document.staff[index];
				  // As Add refuses one, under the same lock: a (name, role)
				  // another row holds, in Add's words rather than the image
				  // list's validation.
				  const bool keeps_own = person.name == name && person.role == role;
				  if(staff_identity_count(document, name, role) > (keeps_own ? 1U : 0U))
				  {
					  listed = true;
					  return false;
				  }
				  // Before the new key is written: the person's own row is the
				  // one use of the previous photo the check expects.
				  change           = detach_changed_photos(document, person.asset_key, asset_key, decided);
				  person.name      = name;
				  person.role      = role;
				  person.email     = email;
				  person.asset_key = asset_key;
				  person.words     = *words;
				  // The stored order is kept: only a move changes it.
				  m_next_open =
				    person_ref{.kind = person_kind::staff, .index = index, .name = name, .role = role, .grad_year = 0};
				  return true;
			  },
			  [&change] { return photo_change_confirmation(change); });
			m_saving_form.clear();
			if(listed)
			{
				set_field_error(name_field, std::string{staff_listed_sentence});
				report(staff_listed_sentence);
				return;
			}

			finish_photo_change(outcome, change);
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
					  report_stale(staff_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report_stale(mismatch_message("nothing changed"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  document.staff[index].published = published;
				  m_next_open                     = ref_of(document, person_kind::staff, index);
				  return true;
			  },
			  [published] {
				  return published ? std::string{"Published. They are visible on the site again."}
				                   : std::string{"Unpublished. They are hidden from the site, but still listed here."};
			  });
		}

		void people_editor_screen::ask_delete(Wt::WContainerWidget* row, Wt::WContainerWidget* actions,
		                                      Wt::WPushButton* opener, const std::string& confirm_id,
		                                      const std::string& name, bool offer_photo, bool staff,
		                                      std::function<void(bool with_photo)> perform)
		{
			// The box, as the question draws it (once per form drawn).
			auto             photo_box = std::make_shared<ui::form_checkbox*>(nullptr);
			ui::confirmation c{
			  .question     = "Delete " + name + "?",
			  .explanation  = "This removes their name, role and note from the site at once and cannot be undone.",
			  .safe_label   = "Cancel",
			  .action_label = "Delete",
			  .action_kind  = ui::button_kind::destructive,
			  .id           = confirm_id,
			  .must_type    = std::nullopt,
			  .on_confirm   = {},
			  .on_cancel    = {},
			  .details      = {},
			};
			if(offer_photo)
			{
				c.details = [photo_box](Wt::WContainerWidget* parent) {
					*photo_box = add_question_box(parent, "person-delete-photo", "Also delete their photo", "");
				};
			}
			// What the box says at the answer: a post without JavaScript
			// leaves an unticked box out, which form_checkbox reads as
			// unticked.
			const auto ticked = [photo_box] { return *photo_box != nullptr && (*photo_box)->isChecked(); };

			if(Wt::WApplication::instance()->environment().ajax())
			{
				c.on_confirm = [this, perform, ticked, staff](const std::string&) {
					perform(ticked());
					// Gone to another address: this screen is retired.
					if(m_navigated)
					{
						return;
					}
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
			c.on_confirm = [this, perform, ticked, put_back](const std::string&) {
				// Every outcome that rebuilds m_host takes the question with
				// it; one that does not (the manifest unreadable, or a save
				// refused) must not leave it standing over hidden buttons.
				const auto built = m_build_serial;
				perform(ticked());
				if(!m_navigated && m_build_serial == built)
				{
					put_back();
				}
			};
			c.on_cancel = put_back;
			actions->hide();
			*box = ui::add_inline_confirmation(row, std::move(c), ui::inline_focus::safe);
		}

		bool people_editor_screen::delete_staff(std::size_t index, std::string identity_name,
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
				end_popup_with(refusal);
				return false;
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
					  report_stale(staff_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report_stale(mismatch_message("nothing was removed"));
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

			return finish_takedown(outcome, identity_name, photo);
		}

		bool people_editor_screen::finish_takedown(const apply_outcome& outcome, const std::string& name,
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
				return false;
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
				return false;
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
				return false;
			}
			if(!file_failure.empty())
			{
				// report() clears the live region's "Removed <name> and
				// their photo.", which this contradicts.
				report(file_failure);
				return false;
			}
			return true;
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

		people_editor_screen::confirmation people_editor_screen::takedown_confirmation(const std::string&    name,
		                                                                               const photo_takedown& photo)
		{
			// A photo kept that the person asked to delete is the note: it
			// is still on the site, which they may need to act on.
			if(photo.path.has_value())
			{
				return {.said = "Removed " + name + " and their photo.", .note = {}};
			}
			if(photo.kept_changed)
			{
				return {.said = "Removed " + name + ".",
				        .note = "Their photo changed since this page loaded, so it was kept."};
			}
			if(photo.kept_in_use)
			{
				return {.said = "Removed " + name + ".",
				        .note = "Their photo is now also used elsewhere, so it was kept."};
			}
			if(!photo.kept_for_drafts.empty())
			{
				return {.said = "Removed " + name + ".",
				        .note = "Their photo was kept because a draft uses it: " +
				                text::join(photo.kept_for_drafts, "; ") + "."};
			}
			return {.said = "Removed. Their details are gone from the site and from every backup.", .note = {}};
		}

		void people_editor_screen::add_photo_kept_note(Wt::WContainerWidget* row, const std::string& prefix,
		                                               const std::string& index_text, const std::string& asset_key)
		{
			// A key naming nothing in the image list has no photo to delete:
			// it is on the dashboard's Missing list, not this row's business.
			if(asset_key.empty() || std::ranges::none_of(m_document.assets, [&asset_key](const asset_entry& a) {
				   return a.key == asset_key;
			   }))
			{
				return;
			}
			// Working copies never keep a person's photo: see detach_person_photo.
			const auto refs = without_copies(m_built_refs);
			if(photo_used_only_by_its_person(refs, asset_key))
			{
				return;
			}
			const auto  drafts      = drafts_using(refs, asset_key);
			const bool  only_drafts = !drafts.empty() && photo_used_only_by_its_person(live_references(refs), asset_key);
			auto* const kept        = add_paragraph(
        row, only_drafts ? "Their photo is used in a draft (" + text::join(drafts, "; ") + "), so it will be kept."
			                          : "Their photo is also used elsewhere, so it will be kept.");
			kept->setId(prefix + "-photo-kept-" + index_text);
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

		people_editor_screen::photo_takedown people_editor_screen::detach_unused_photo(
		  media::manifest_document& document, const std::string& key)
		{
			photo_takedown photo;
			photo.key = key;
			// As detach_person_photo counts: drafts keep it, copies do not.
			const auto refs = without_copies(collect_image_references(m_ctx, document));
			if(std::ranges::any_of(refs, [&key](const image_reference& ref) { return ref.key == key; }))
			{
				auto       drafts = drafts_using(refs, key);
				const bool only_drafts =
				  !drafts.empty() && std::ranges::none_of(live_references(refs),
				                                          [&key](const image_reference& ref) { return ref.key == key; });
				if(only_drafts)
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

		people_editor_screen::photo_change people_editor_screen::detach_changed_photos(
		  media::manifest_document& document, const std::string& saved_key, const std::string& new_key,
		  const std::optional<photo_deletes>& decided)
		{
			photo_change change;
			if(!decided.has_value())
			{
				return change;
			}
			change.previous =
			  detach_previous_photo(document, saved_key, new_key, !decided->previous.empty(), decided->previous);
			for(const auto& key: decided->replaced)
			{
				// Never what the Save keeps, nor what the row still names.
				if(key.empty() || key == new_key || key == saved_key)
				{
					continue;
				}
				change.replaced.push_back(detach_unused_photo(document, key));
			}
			return change;
		}

		std::string people_editor_screen::photo_change_refusal(const std::optional<photo_deletes>& decided)
		{
			// A Save that would delete nothing is not checked: only the answer
			// to the question can delete.
			if(!decided.has_value() || !decided->any())
			{
				return {};
			}
			return content_delete_refusal(m_users, m_session, m_on_signed_out, "saved");
		}

		people_editor_screen::confirmation people_editor_screen::photo_change_confirmation(const photo_change& change)
		{
			// `said` is the confirmation, a toast: what was done. `note` is
			// what the Save could not do as asked (a photo kept, none
			// deleted), which the person may need to act on after the toast
			// has gone, so it stays in place (status_region::announce).
			const auto&  photo = change.previous;
			confirmation out{.said = "Saved.", .note = {}};
			const auto   add_note = [&out](const std::string& sentence) {
        out.note += (out.note.empty() ? "" : " ") + sentence;
			};
			if(photo.path.has_value())
			{
				out.said = "Saved. Their previous photo was deleted.";
			}
			else if(photo.kept_changed)
			{
				add_note("Their photo had changed since this page loaded, so none was deleted.");
			}
			else if(photo.kept_in_use)
			{
				add_note("Their previous photo is now also used elsewhere, so it was kept.");
			}
			else if(!photo.kept_for_drafts.empty())
			{
				add_note("Their previous photo was kept because a draft uses it: " +
				         text::join(photo.kept_for_drafts, "; ") + ".");
			}
			const auto deleted =
			  std::ranges::count_if(change.replaced, [](const photo_takedown& p) { return p.path.has_value(); });
			// Kept because something else uses it. Kept for a draft is said per
			// photo below, naming the drafts, as the previous photo's sentence
			// does; one whose entry was gone already (deleted elsewhere since
			// the question) had nothing left to delete and is not said, as a
			// previous photo already gone is not.
			const auto kept =
			  std::ranges::count_if(change.replaced, [](const photo_takedown& p) { return p.kept_in_use; });
			const auto too = photo.path.has_value() ? std::string{" too"} : std::string{};
			if(deleted == 1)
			{
				out.said += " The photo you replaced before saving was deleted" + too + ".";
			}
			else if(deleted > 1)
			{
				out.said +=
				  " The " + std::to_string(deleted) + " photos you replaced before saving were deleted" + too + ".";
			}
			if(kept == 1 && change.replaced.size() == 1)
			{
				add_note("The photo you replaced before saving is now used elsewhere, so it was kept.");
			}
			else if(kept == 1)
			{
				add_note("One of the photos you replaced before saving is now used elsewhere, so it was kept.");
			}
			else if(kept > 1)
			{
				add_note(std::to_string(kept) +
				         " of the photos you replaced before saving are now used elsewhere, so they were kept.");
			}
			for(const auto& replaced: change.replaced)
			{
				if(replaced.kept_for_drafts.empty())
				{
					continue;
				}
				const auto which = change.replaced.size() == 1
				                     ? std::string{"The photo you replaced before saving"}
				                     : "The photo you replaced before saving, " + replaced.key + ",";
				add_note(which + " was kept because a draft uses it: " + text::join(replaced.kept_for_drafts, "; ") + ".");
			}
			return out;
		}

		void people_editor_screen::strip_from_copies(const std::string& key)
		{
			strip_deleted_key(m_ctx, key);
		}

		void people_editor_screen::finish_photo_change(const apply_outcome& outcome, const photo_change& change)
		{
			// Nothing saved, nothing detached from the file on disk: apply()
			// has already said why.
			if(!outcome.saved)
			{
				return;
			}
			// Each detached photo: out of the copies, then its file. The
			// manifest first, the file second, as finish_takedown does, and
			// whatever the rescan said: the entry is gone from the file on disk
			// either way. No purge_backups(): see its declaration.
			std::vector<std::string> failures;
			const auto               finish = [this, &failures](const photo_takedown& photo, const std::string& file) {
        if(!photo.path.has_value())
        {
          return;
        }
        strip_from_copies(photo.key);
        const auto fate = remove_unnamed_file(m_ctx, m_document, *photo.path, photo.key);
        if(fate == file_fate::failed)
        {
          failures.push_back(file + " could not be deleted. It is listed on the dashboard under image files "
					                                                      "not in the image list; delete it there to finish removing it.");
        }
        else if(fate == file_fate::shared)
        {
          // As in finish_takedown: still served from img/, so not
          // announced as deleted.
          const auto other = media::entry_naming(m_document, m_ctx.media_dir, *photo.path);
          failures.push_back(file + " is also used by " +
					                                 (other.has_value() ? "the image " + *other : std::string{"another image"}) +
					                                 ", so it was kept. Delete or replace that image on /admin/media to finish "
					                                               "removing it.");
        }
			};
			finish(change.previous, "their previous photo's file");
			for(const auto& photo: change.replaced)
			{
				finish(photo, "the file of the photo you replaced before saving (" + photo.key + ")");
			}
			if(failures.empty())
			{
				return;
			}
			// "Saved, but …" once, each later failure its own sentence.
			std::string file_failure = "Saved, but " + failures.front();
			for(std::size_t i = 1; i < failures.size(); ++i)
			{
				auto sentence = failures[i];
				sentence[0]   = static_cast<char>(std::toupper(static_cast<unsigned char>(sentence[0])));
				file_failure += " " + sentence;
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
		                                       std::optional<photo_deletes> decided, const save_asker& ask)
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

			// See save_staff: asked first when a photo could go.
			if(!decided.has_value())
			{
				const auto saved = index < m_document.alumni.size() ? m_document.alumni[index].asset_key : std::string{};
				if(const auto choices = save_choices(saved, asset_key); choices.any())
				{
					ask(choices, std::string{name});
					return;
				}
			}

			if(const auto refusal = photo_change_refusal(decided); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			photo_change change;
			// Through the file removal too: see save_staff.
			const auto held    = m_manifest.hold_writes();
			bool       listed  = false;
			m_saving_form      = "alumni-form-" + std::to_string(index);
			const auto outcome = apply(
			  [this, index, identity_name, identity_grad_year, name, grad_year = *year, role, note, asset_key, &decided,
			   &change, &words, &listed](media::manifest_document& document) -> bool {
				  switch(alumni_identity_check(m_document, document, index, identity_name, identity_grad_year))
				  {
				  case identity_check::ambiguous:
					  report_stale(alumni_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report_stale(mismatch_message("nothing was saved"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  auto& person = document.alumni[index];
				  // See save_staff: a (name, year) another row holds.
				  const bool keeps_own = person.name == name && person.grad_year == grad_year;
				  if(alumni_identity_count(document, name, grad_year) > (keeps_own ? 1U : 0U))
				  {
					  listed = true;
					  return false;
				  }
				  // See save_staff: before the new key is written.
				  change           = detach_changed_photos(document, person.asset_key, asset_key, decided);
				  person.name      = name;
				  person.grad_year = grad_year;
				  person.team_role = role;
				  person.note      = note;
				  person.asset_key = asset_key;
				  person.words     = *words;
				  // A new year moves them last in that year's group; else
				  // the array is only grouped (people_order.hpp).
				  const auto now_at = grad_year != identity_grad_year
				                        ? move_alumnus_to_year(document.alumni, index, grad_year)
				                        : group_alumni(document.alumni)[index];
				  m_saving_form     = "alumni-form-" + std::to_string(now_at);
				  m_next_open       = ref_of(document, person_kind::alumni, now_at);
				  return true;
			  },
			  [&change] { return photo_change_confirmation(change); });
			m_saving_form.clear();
			if(listed)
			{
				set_field_error(name_field, std::string{alumni_listed_sentence});
				report(alumni_listed_sentence);
				return;
			}

			finish_photo_change(outcome, change);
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
					  report_stale(alumni_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report_stale(mismatch_message("nothing changed"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  document.alumni[index].published = published;
				  m_next_open = ref_of(document, person_kind::alumni, group_alumni(document.alumni)[index]);
				  return true;
			  },
			  [published] {
				  return published ? std::string{"Published. They are visible on the site again."}
				                   : std::string{"Unpublished. They are hidden from the site, but still listed here."};
			  });
		}

		bool people_editor_screen::delete_alumni(std::size_t index, std::string identity_name, int identity_grad_year,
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
				end_popup_with(refusal);
				return false;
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
					  report_stale(alumni_ambiguous_message());
					  return false;
				  case identity_check::mismatch:
					  report_stale(mismatch_message("nothing was removed"));
					  return false;
				  case identity_check::ok:
					  break;
				  }
				  if(with_photo)
				  {
					  photo = detach_person_photo(document, document.alumni[index].asset_key, offered_key);
				  }
				  document.alumni.erase(document.alumni.begin() + static_cast<std::ptrdiff_t>(index));
				  group_alumni(document.alumni);
				  return true;
			  },
			  [&identity_name, &photo] { return takedown_confirmation(identity_name, photo); });

			// See finish_takedown, shared with delete_staff.
			return finish_takedown(outcome, identity_name, photo);
		}


		std::string people_editor_screen::mismatch_message(const std::string& outcome, bool move) const
		{
			if(person_page())
			{
				return std::string{page_stale_sentence};
			}
			return move ? std::string{popup_stale_move_sentence} : identity_mismatch_message(outcome);
		}

		void people_editor_screen::go_to(const std::string& path, const std::string& notice, const std::string& focus)
		{
			m_navigated = true;
			if(m_carry_notice)
			{
				m_carry_notice(
				  {.text = notice, .focus_id = focus, .note = notice == m_last_announced ? m_last_note : std::string{}});
			}
			// As after_add: marked new but not rendered, so a post without
			// JavaScript is answered with a 302 to the new address.
			auto* const app = Wt::WApplication::instance();
			app->setInternalPath(path, false);
			app->internalPathChanged().emit(app->internalPath());
		}

		void people_editor_screen::refocus(const std::string& id)
		{
			auto* target = findById(id);
			if(auto* const control = dynamic_cast<Wt::WFormWidget*>(target); control != nullptr && !control->isEnabled())
			{
				target = nullptr;
			}
			const std::string chosen = target != nullptr ? id : std::string{"person-position"};
			if(target == nullptr)
			{
				target = findById(chosen);
			}
			if(target == nullptr)
			{
				return;
			}
			if(Wt::WApplication::instance()->environment().ajax())
			{
				ui::focus_in_place({chosen});
				return;
			}
			// The plain page is drawn whole by the post's answer: autofocus
			// is what the browser reads.
			target->setAttributeValue("autofocus", "autofocus");
		}

		void people_editor_screen::after_person_write(const std::string& notice, const std::string& focus, bool move)
		{
			if(m_navigated || !m_open.has_value())
			{
				return;
			}
			if(popup_active())
			{
				if(move)
				{
					// The typing stays: only where they stand is redrawn.
					m_position_holder->clear();
					draw_position(m_position_holder);
				}
				else
				{
					m_saved_form = std::string{kind_text(m_open->kind)} + "-form-" + std::to_string(m_open->index);
					fill_person_popup(true);
					m_saved_form.clear();
					// The summary and its note were kept, holding what the
					// write said (a caveat after a save whose rescan was
					// incomplete, or what it kept), and the toast is raised:
					// nothing is said twice. A caveat keeps the focus.
					if(auto* const summary = m_person_status.summary(); summary != nullptr && !summary->isHidden())
					{
						ui::focus_in_place({summary->id()});
						return;
					}
					if(!notice.empty() && notice != m_last_announced)
					{
						m_person_status.announce(notice);
					}
				}
				refocus(focus);
				return;
			}
			if(!person_page())
			{
				return;
			}
			if(m_open->index != m_page_index)
			{
				go_to(person_path(m_open->kind, m_open->index), notice, focus);
				return;
			}
			refocus(focus);
		}

		void people_editor_screen::build_person_page()
		{
			m_built_refs = collect_image_references(m_ctx, m_document);
			if(m_open.has_value() && holds(m_document, *m_open))
			{
				auto* const heading = add_heading(m_host, "h2", m_open->name);
				heading->setId("person-heading");
				m_staff_heading  = heading;
				m_alumni_heading = heading;
				draw_person(m_host);
			}
			// Always the way back, and alone once the person the page was
			// opened for is no longer at its index (the summary says why).
			auto* const back = m_host->addNew<Wt::WAnchor>(ui::page_link("/admin/media/people"));
			ui::set_plain_text(back, "Back to people");
			back->setId("person-back");
			back->setStyleClass("person-back");
		}

		void people_editor_screen::draw_position(Wt::WContainerWidget* body)
		{
			const auto  where = position_of(m_document, *m_open);
			auto* const block = body->addNew<Wt::WContainerWidget>();
			block->setStyleClass("person-position-block");
			block->setAttributeValue("role", "group");
			block->setAttributeValue("aria-labelledby", "person-position");
			auto* const sentence = add_paragraph(block, where.sentence);
			sentence->setId("person-position");
			sentence->setStyleClass("person-position");
			if(where.count < 2)
			{
				return;
			}
			auto* const moves = block->addNew<Wt::WContainerWidget>();
			moves->setStyleClass("admin-actions person-moves");
			const struct
			{
				move_to     move;
				const char* label;
				const char* id;
			} buttons[] = {
			  {move_to::first, "First", "person-first"},
			  {move_to::earlier, "Move earlier", "person-earlier"},
			  {move_to::later, "Move later", "person-later"},
			  {move_to::last, "Last", "person-last"},
			};
			for(const auto& b: buttons)
			{
				auto* const button =
				  ui::add_button(moves, b.label, ui::button_kind::secondary, b.id, ui::button_size::small);
				// Never part of the person's form: a move is not a save.
				button->setAttributeValue("formnovalidate", "formnovalidate");
				const auto to = target_of(b.move, where.position, where.count);
				button->setDisabled(to == where.position);
				button->clicked().connect(this, [this, move = b.move, id = std::string{b.id}] { move_person(move, id); });
			}
		}

		void people_editor_screen::move_person(move_to move, const std::string& pressed_id)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = content_write_refusal(m_session, "moved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			if(!m_open.has_value())
			{
				return;
			}
			const auto  ref = *m_open;
			std::string sentence;

			const auto mutate = [this, &ref, move, &sentence](media::manifest_document& document) -> bool {
				const auto check = ref.kind == person_kind::staff
				                     ? staff_identity_check(m_document, document, ref.index, ref.name, ref.role)
				                     : alumni_identity_check(m_document, document, ref.index, ref.name, ref.grad_year);
				switch(check)
				{
				case identity_check::ambiguous:
					report_stale(ref.kind == person_kind::staff ? staff_ambiguous_message() : alumni_ambiguous_message());
					return false;
				case identity_check::mismatch:
					report_stale(mismatch_message("nothing was moved", true));
					return false;
				case identity_check::ok:
					break;
				}
				const auto where = position_of(document, ref);
				const auto to    = target_of(move, where.position, where.count);
				sentence         = position_announcement(to, where.count);
				if(ref.kind == person_kind::staff)
				{
					move_staff(document.staff, ref.index, to);
					m_next_open = ref;
				}
				else
				{
					const auto now_at = move_alumnus(document.alumni, ref.index, to);
					m_next_open       = ref_of(document, person_kind::alumni, now_at);
				}
				return true;
			};
			const auto outcome = apply(mutate, [&sentence] { return sentence; });
			if(outcome.saved)
			{
				after_person_write(sentence, pressed_id, true);
			}
		}

		void people_editor_screen::drop_person(const std::string& grid_id, int from, int to, int build)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = content_write_refusal(m_session, "moved"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			// Lifted from a grid an earlier build drew (a second drag sent
			// before the first's redraw arrived): its places are not m_drawn's.
			if(build != static_cast<int>(m_build_serial))
			{
				report(popup_stale_move_sentence);
				return;
			}
			const auto drawn = m_drawn.find(grid_id);
			if(m_view != people_view::list || drawn == m_drawn.end() || from < 0 || to < 0 || from == to)
			{
				return;
			}
			const auto expected = drawn->second;
			const auto count    = expected.size();
			if(static_cast<std::size_t>(from) >= count || static_cast<std::size_t>(to) >= count)
			{
				return;
			}
			const auto ref = expected[static_cast<std::size_t>(from)];
			// What tells the people of one grid apart (people_order.hpp).
			const auto keys_of = [](const std::vector<person_ref>& refs) {
				std::vector<person_key> keys;
				for(const auto& person: refs)
				{
					keys.push_back(person.kind == person_kind::staff ? staff_key(person.name, person.role)
					                                                 : alumni_key(person.name, person.grad_year));
				}
				return keys;
			};
			std::string sentence;
			std::string card;
			bool        in_place = false;

			const auto mutate = [&](media::manifest_document& document) -> bool {
				const bool staff     = ref.kind == person_kind::staff;
				const bool ambiguous = staff ? staff_identity_count(m_document, ref.name, ref.role) > 1 ||
				                                 staff_identity_count(document, ref.name, ref.role) > 1
				                             : alumni_identity_count(m_document, ref.name, ref.grad_year) > 1 ||
				                                 alumni_identity_count(document, ref.name, ref.grad_year) > 1;
				if(ambiguous)
				{
					report(staff ? staff_ambiguous_message() : alumni_ambiguous_message());
					return false;
				}
				// The place is the people drawn either side of it (the Pages
				// list's rule, place_drop): refused only when the person, or
				// those neighbours, are gone from the grid or swapped. Someone
				// added or removed elsewhere in it moves nothing; an alumnus
				// whose year changed is gone from this year's grid.
				const auto current = grid_refs(document, grid_id);
				const auto place   = place_drop(keys_of(expected), keys_of(current), static_cast<std::size_t>(from),
				                                static_cast<std::size_t>(to));
				if(!place.has_value())
				{
					report(popup_stale_move_sentence);
					return false;
				}
				const auto index = current[place->from].index;
				// Back in its own place (someone made the same move first):
				// nothing to write or say, and the focus kept on their card
				// through the redraw.
				if(place->from == place->to)
				{
					card     = person_card_anchor(staff, index);
					in_place = true;
					return false;
				}
				sentence = "Moved " + ref.name + " to position " + std::to_string(place->to + 1) + " of " +
				           std::to_string(place->count) + ".";
				if(staff)
				{
					move_staff(document.staff, index, place->to);
					card = person_card_anchor(true, index);
				}
				else
				{
					card = person_card_anchor(false, move_alumnus(document.alumni, index, place->to));
				}
				return true;
			};
			if(apply(mutate, [&sentence] { return sentence; }).saved || in_place)
			{
				ui::focus_in_place({card});
			}
		}

		person_card people_editor_screen::card_for(person_kind kind, std::size_t index,
		                                           const std::string& accessible_name) const
		{
			const bool  staff = kind == person_kind::staff;
			const auto& name  = staff ? m_document.staff[index].name : m_document.alumni[index].name;
			const auto& key   = staff ? m_document.staff[index].asset_key : m_document.alumni[index].asset_key;
			person_card card{.id              = person_card_anchor(staff, index),
			                 .name            = name,
			                 .accessible_name = accessible_name,
			                 .picture         = {},
			                 .on_site   = staff ? m_document.staff[index].published : m_document.alumni[index].published,
			                 .index     = index,
			                 .page_path = person_path(kind, index)};
			// A listed image only; the 800 px copy where the scan found one.
			if(!key.empty())
			{
				if(const auto listed = std::ranges::find(m_document.assets, key, &asset_entry::key);
				   listed != m_document.assets.end())
				{
					const auto record = m_ctx.media.find_asset(key);
					card.picture      = picture_url(record.has_value() ? *record : *listed, true);
				}
			}
			return card;
		}

		void people_editor_screen::open_person(person_kind kind, std::size_t index)
		{
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			if(const auto refusal = content_write_refusal(m_session, "opened"); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}
			const auto count = kind == person_kind::staff ? m_document.staff.size() : m_document.alumni.size();
			if(index >= count)
			{
				return;
			}
			m_open = ref_of(m_document, kind, index);
			// A person opened afresh: the photos replaced before saving are
			// counted from here.
			m_chain.clear();
			fill_person_popup();
			if(auto* const card = m_host->findById(person_card_anchor(kind == person_kind::staff, index));
			   card != nullptr)
			{
				m_person_dialog->return_focus_to(*card);
			}
			m_person_dialog->open();
			if(auto* const name = findById(std::string{kind_text(kind)} + "-name-" + std::to_string(index));
			   name != nullptr)
			{
				name->setFocus();
			}
		}

		void people_editor_screen::fill_person_popup(const bool refill)
		{
			m_person_dialog->set_title(m_open->name);
			m_retired_body.reset();
			if(refill && m_person_body != nullptr)
			{
				// The summary and note stay; the person is drawn in one new
				// div, so everything below it is written as HTML.
				auto* const holder = dynamic_cast<Wt::WContainerWidget*>(m_person_body->parent());
				m_retired_body     = holder->removeWidget(m_person_body);
				m_person_body      = holder->addNew<Wt::WContainerWidget>();
			}
			else
			{
				auto* const content = m_person_dialog->content();
				content->clear();
				m_retired_person.reset();
				// One new div, so everything below it is written as HTML.
				auto* const holder = content->addNew<Wt::WContainerWidget>();
				m_person_status.attach(holder, "person-summary");
				m_person_body = holder->addNew<Wt::WContainerWidget>();
			}
			// The screen's built references, for the photo choice.
			if(m_built_refs.empty())
			{
				m_built_refs = collect_image_references(m_ctx, m_document);
			}
			draw_person(m_person_body);
		}

		void people_editor_screen::remember_key(const std::string& key)
		{
			const auto trimmed = std::string{trim(key)};
			if(trimmed.empty() || (!m_chain.empty() && m_chain.back() == trimmed))
			{
				return;
			}
			m_chain.push_back(trimmed);
		}

		photo_save_choices people_editor_screen::save_choices(const std::string& saved_key, const std::string& new_key)
		{
			const auto loaded = m_manifest.load();
			if(!loaded.errors.empty())
			{
				// The Save's own apply() says why; nothing is offered.
				return {};
			}
			// Counted as the takedown counts them: drafts keep a photo, copies
			// do not.
			const auto refs = without_copies(collect_image_references(m_ctx, loaded.document));
			return choices_for_save(
			  saved_key, new_key, m_chain,
			  [&refs](const std::string& key) {
				  return static_cast<int>(
				    std::ranges::count_if(refs, [&key](const image_reference& ref) { return ref.key == key; }));
			  },
			  [&loaded](const std::string& key) {
				  return std::ranges::any_of(loaded.document.assets,
				                             [&key](const asset_entry& a) { return a.key == key; });
			  });
		}

		bool people_editor_screen::delete_offers_photo(const std::string& key)
		{
			if(key.empty())
			{
				return false;
			}
			const auto loaded = m_manifest.load();
			if(!loaded.errors.empty() ||
			   std::ranges::none_of(loaded.document.assets, [&key](const asset_entry& a) { return a.key == key; }))
			{
				return false;
			}
			return photo_used_only_by_its_person(without_copies(collect_image_references(m_ctx, loaded.document)), key);
		}

		void people_editor_screen::run_save(const form_save& save, const std::string& kind, Wt::WContainerWidget* form,
		                                    Wt::WContainerWidget* actions, Wt::WPushButton* opener,
		                                    std::optional<photo_deletes> decided)
		{
			const auto writes = m_writes;
			save(std::move(decided),
			     [this, save, kind, form, actions, opener](const photo_save_choices& choices, const std::string& name) {
				     ask_save_photos(form, actions, opener, choices, name,
				                     [this, save, kind, form, actions, opener](photo_deletes answer) {
					                     run_save(save, kind, form, actions, opener, std::move(answer));
				                     });
			     });
			if(m_writes != writes)
			{
				// Saved: the photos the chain held were asked about, and the
				// saved key is the person's own now.
				m_chain.clear();
				if(m_open.has_value())
				{
					after_person_write(m_last_announced, kind + "-save-" + std::to_string(m_open->index));
				}
			}
		}

		void people_editor_screen::ask_save_photos(Wt::WContainerWidget* form, Wt::WContainerWidget* actions,
		                                           Wt::WPushButton* opener, const photo_save_choices& choices,
		                                           const std::string& name, std::function<void(photo_deletes)> answer)
		{
			struct boxes
			{
				ui::form_checkbox* previous{nullptr};
				ui::form_checkbox* replaced{nullptr};
			};
			auto       drawn    = std::make_shared<boxes>();
			const auto replaced = choices.replaced;
			const auto replaced_label =
			  replaced.size() == 1
			    ? "Also delete the photo you replaced before saving (" + replaced.front() + ")"
			    : "Also delete the " + std::to_string(replaced.size()) + " photos you replaced before saving";
			ui::confirmation c{
			  .question     = "Save " + name + "'s changes?",
			  .explanation  = choices.previous.has_value()
			                    ? "Their previous photo, " + *choices.previous + ", isn't used anywhere else on the site."
			                    : std::string{},
			  .safe_label   = "Cancel",
			  .action_label = "Save",
			  .action_kind  = ui::button_kind::primary,
			  .id           = "person-save-photo",
			  .must_type    = std::nullopt,
			  .on_confirm   = {},
			  .on_cancel    = {},
			  .details =
			    [drawn, choices, replaced_label](Wt::WContainerWidget* parent) {
				    if(choices.previous.has_value())
				    {
					    drawn->previous =
					      add_question_box(parent, "person-save-photo-previous", "Also delete their previous photo",
					                       std::string{previous_photo_hint});
				    }
				    if(!choices.replaced.empty())
				    {
					    drawn->replaced = add_question_box(parent, "person-save-photo-replaced", replaced_label, "");
				    }
			    },
			};
			// What the boxes say at the Save: the keys the question named.
			const auto decided = [drawn, choices] {
				photo_deletes d;
				if(drawn->previous != nullptr && drawn->previous->isChecked() && choices.previous.has_value())
				{
					d.previous = *choices.previous;
				}
				if(drawn->replaced != nullptr && drawn->replaced->isChecked())
				{
					d.replaced = choices.replaced;
				}
				return d;
			};

			if(Wt::WApplication::instance()->environment().ajax())
			{
				c.on_confirm = [this, answer, decided](const std::string&) {
					answer(decided());
					if(m_navigated)
					{
						return;
					}
					// The popup is still open on its person: the popup's
					// summary when the Save was refused (it says why), else
					// back to their Save, refilled where the write left them.
					if(m_open.has_value())
					{
						const auto save_id = std::string{kind_text(m_open->kind)} + "-save-" + std::to_string(m_open->index);
						if(auto* const target = findById(save_id); target != nullptr && popup_active())
						{
							m_confirm->focus_after(m_person_status, target);
							return;
						}
					}
					// No Save to go back to: the popup ended, because who it
					// showed is no longer at that index (end_popup_with), and
					// the screen's summary says so. Every other answer leaves
					// the popup open on its person's Save, refilled or not, so
					// the summary is always showing here.
					m_confirm->focus_after(status(), nullptr);
				};
				m_confirm->ask(std::move(c), *opener);
				return;
			}

			// Without JavaScript: in place of the form's buttons, as Delete.
			auto       box      = std::make_shared<Wt::WContainerWidget*>(nullptr);
			const auto put_back = [this, form, actions, box] {
				m_retired_question = form->removeWidget(*box);
				actions->show();
			};
			c.on_confirm = [this, answer, decided, put_back](const std::string&) {
				const auto built = m_build_serial;
				answer(decided());
				if(!m_navigated && m_build_serial == built)
				{
					put_back();
				}
			};
			c.on_cancel = put_back;
			actions->hide();
			*box = ui::add_inline_confirmation(form, std::move(c), ui::inline_focus::safe);
		}

		void people_editor_screen::draw_person(Wt::WContainerWidget* body)
		{
			const auto          ref        = *m_open;
			const bool          staff      = ref.kind == person_kind::staff;
			const auto          kind       = std::string{kind_text(ref.kind)};
			const auto          index_text = std::to_string(ref.index);
			const auto          form_id    = kind + "-form-" + index_text;
			const person_naming naming{kind, index_text, ""};

			m_position_holder = body->addNew<Wt::WContainerWidget>();
			draw_position(m_position_holder);

			auto* const form = body->addNew<Wt::WContainerWidget>();
			form->setStyleClass("admin-form person-form");
			ui::track_dirty(form, form_id);

			const bool  may_delete = may_edit_content(m_session);
			const auto& asset_key =
			  staff ? m_document.staff[ref.index].asset_key : m_document.alumni[ref.index].asset_key;
			const bool published =
			  staff ? m_document.staff[ref.index].published : m_document.alumni[ref.index].published;

			// Every key uploaded into the Photo field, for the Save question.
			const auto uploaded = [this](const std::string& key) { remember_key(key); };
			form_save  save;
			if(staff)
			{
				const auto controls = add_staff_fields(form, naming, m_document.staff[ref.index], form_id, uploaded);
				save                = [this, controls](std::optional<photo_deletes> decided, const save_asker& ask) {
          const auto r = *m_open;
          save_staff(r.index, r.name, r.role, controls.name, controls.role, controls.email, controls.asset.control,
					                          controls.place, std::move(decided), ask);
				};
			}
			else
			{
				const auto controls = add_alumni_fields(form, naming, m_document.alumni[ref.index], form_id, uploaded);
				save                = [this, controls](std::optional<photo_deletes> decided, const save_asker& ask) {
          const auto r = *m_open;
          save_alumni(r.index, r.name, r.grad_year, controls.name, controls.year, controls.role, controls.note,
					                           controls.asset.control, controls.place, std::move(decided), ask);
				};
			}
			if(may_delete)
			{
				add_photo_kept_note(form, kind, index_text, asset_key);
			}

			// One row: "On the site" (or, without JavaScript, Publish /
			// Unpublish) at the left, Save and Delete pushed to the right.
			auto* const actions = form->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions person-actions");
			auto* const on_site = actions->addNew<Wt::WContainerWidget>();
			on_site->setStyleClass("person-actions-on-site");
			auto* const buttons = actions->addNew<Wt::WContainerWidget>();
			buttons->setStyleClass("person-actions-buttons");
			auto* const save_button =
			  ui::add_button(buttons, "Save", ui::button_kind::primary, kind + "-save-" + index_text);
			ui::follow_dirty(save_button, form_id, "Save", "people-editor-summary", m_saved_form == form_id);
			save_button->clicked().connect(this, [this, save, kind, form, actions, save_button] {
				run_save(save, kind, form, actions, save_button, std::nullopt);
			});

			// Publish / Unpublish: with JavaScript one "On the site" switch,
			// without, the button it replaced. Both run the same write; the
			// answer says whether it changed the manifest.
			const auto set_published = [this, staff](bool next) {
				const auto r      = *m_open;
				const auto writes = m_writes;
				if(staff)
				{
					set_staff_published(r.index, r.name, r.role, next);
				}
				else
				{
					set_alumni_published(r.index, r.name, r.grad_year, next);
				}
				return m_writes != writes && m_open.has_value();
			};
			on_site->addNew<ui::scripted_slot>(
			  [this, set_published, kind, index_text, published](Wt::WContainerWidget* slot) {
				  auto* const sw = ui::add_switch(slot, kind + "-on-site-" + index_text, "On the site", published);
				  // It acts at once, so it is no unsaved work for the form or the popup.
				  sw->setAttributeValue("data-dirty-ignore", "");
				  sw->setAttributeValue("data-dialog-ignore", "");
				  const auto serial   = m_build_serial;
				  const auto focus_id = sw->id();
				  sw->changed().connect(this, [this, set_published, sw, serial, focus_id, published] {
					  // The sign-in first: signed out, this screen is retired and
					  // nothing app-level may follow.
					  if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
					  {
						  return;
					  }
					  const bool next  = sw->isChecked();
					  const bool popup = popup_active();
					  // An exception must not leave the flag set.
					  struct keep_focus_guard
					  {
						  bool& flag;
						  explicit keep_focus_guard(bool& f): flag(f) { flag = true; }
						  ~keep_focus_guard() { flag = false; }
					  };
					  bool wrote = false;
					  {
						  const keep_focus_guard guard(m_keep_focus);
						  wrote = set_published(next);
					  }
					  if(wrote)
					  {
						  after_person_write(m_last_announced, focus_id);
						  return;
					  }
					  // Refused or nothing written: put it back, as stored,
					  // unless the refusal already rebuilt the screen or ended
					  // the popup holding it. Then the summary takes the focus,
					  // which never lands on nothing.
					  if(!m_navigated && m_open.has_value() && m_build_serial == serial && popup_active() == popup)
					  {
						  sw->setChecked(published);
						  ui::focus_in_place({focus_id});
						  return;
					  }
					  if(!m_navigated)
					  {
						  auto* const summary = popup_active() ? m_person_status.summary() : status().summary();
						  if(summary != nullptr && !summary->isHidden())
						  {
							  // The pressed switch is gone: not setFocus.
							  ui::focus_in_place({summary->id()});
						  }
					  }
				  });
			  },
			  [this, set_published, kind, index_text, published](Wt::WContainerWidget* slot) {
				  auto* const publish_button =
				    ui::add_button(slot, published ? "Unpublish" : "Publish", ui::button_kind::secondary,
				                   (published ? kind + "-unpublish-" : kind + "-publish-") + index_text);
				  publish_button->clicked().connect(this, [this, set_published, next = !published, kind] {
					  if(set_published(next))
					  {
						  after_person_write(m_last_announced,
						                     kind + (next ? "-unpublish-" : "-publish-") + std::to_string(m_open->index));
					  }
				  });
			  });

			if(!may_delete)
			{
				return;
			}
			auto* const delete_button =
			  ui::add_button(buttons, "Delete", ui::button_kind::destructive, kind + "-delete-" + index_text);
			delete_button->clicked().connect(this, [this, form, actions, delete_button, staff, kind, index_text] {
				const auto r = *m_open;
				// The photo the question is about: the person's as this
				// screen shows them, offered when, on a fresh read, it is
				// listed and theirs alone.
				const auto offered_key =
				  staff ? (r.index < m_document.staff.size() ? m_document.staff[r.index].asset_key : std::string{})
				        : (r.index < m_document.alumni.size() ? m_document.alumni[r.index].asset_key : std::string{});
				ask_delete(form, actions, delete_button, kind + "-delete-confirm-" + index_text, r.name,
				           delete_offers_photo(offered_key), staff, [this, staff, offered_key](bool with_photo) {
					           const auto who    = *m_open;
					           const auto writes = m_writes;
					           m_said.clear();
					           m_said_note.clear();
					           // The popup stays open until the person is gone,
					           // so a refusal keeps what was typed in it.
					           const bool clean =
					             staff ? delete_staff(who.index, who.name, who.role, with_photo, offered_key)
					                   : delete_alumni(who.index, who.name, who.grad_year, with_photo, offered_key);
					           if(m_writes != writes && popup_active())
					           {
						           // Removed: what the takedown said in the popup
						           // is said on the screen, where the person was.
						           // The focus goes to a failure's summary, else the
						           // section's heading. Never a kept photo's note:
						           // toast.js empties it a moment and writes its
						           // words again once the popup has closed
						           // (ntrToast.note), so the focus would land on an
						           // empty element; the rewrite is heard as a polite
						           // change wherever the focus is. Never the summary
						           // a success hides, which takes no focus.
						           const auto said     = m_said;
						           const auto note     = m_said_note;
						           const auto alert    = m_said_alert;
						           const auto focus_id = alert && !said.empty() ? std::string{"people-editor-summary"}
						                                                        : std::string{staff ? "people-staff-heading"
						                                                                            : "people-alumni-heading"};
						           if(auto* const target = findById(focus_id); target != nullptr)
						           {
							           m_person_dialog->return_focus_to(*target);
						           }
						           m_person_dialog->close();
						           if(!said.empty())
						           {
							           if(alert)
							           {
								           admin_shell::report(said);
							           }
							           else
							           {
								           admin_shell::announce(said, note);
							           }
						           }
					           }
					           if(clean && person_page())
					           {
						           go_to("/admin/media/people", m_last_announced,
						                 staff ? "people-staff-heading" : "people-alumni-heading");
					           }
				           });
			});
		}

		template<class Mutate, class Confirm>
		people_editor_screen::apply_outcome people_editor_screen::apply(Mutate mutate, Confirm confirm)
		{
			// From the load to the save: see manifest_writer::hold_writes.
			const auto held   = m_manifest.hold_writes();
			auto       loaded = m_manifest.load();
			m_next_open.reset();
			m_last_announced.clear();
			m_last_note.clear();
			m_stale.reset();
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
				m_next_open.reset();
				if(m_stale.has_value() && popup_active())
				{
					// The popup's person is no longer who it shows: it ends,
					// and the screen says why.
					const auto message = std::move(*m_stale);
					m_stale.reset();
					end_popup_with(message);
					return {};
				}
				// An Add page holds only its form, with the typing the refusal
				// keeps: nothing on it to refresh.
				if(m_view == people_view::list || person_page())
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
				m_next_open.reset();
				return {};
			}

			m_document = std::move(loaded.document);
			// The person a page or the popup is for, where the write left
			// them (a write that did not set it leaves them as they were).
			if(m_next_open.has_value() && m_open.has_value())
			{
				m_open = std::move(m_next_open);
			}
			m_next_open.reset();
			++m_writes;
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
				if constexpr(std::is_same_v<std::invoke_result_t<Confirm>, confirmation>)
				{
					auto said        = confirm();
					m_last_announced = std::move(said.said);
					m_last_note      = std::move(said.note);
				}
				else
				{
					m_last_announced = confirm();
				}
				announce(m_last_announced, m_last_note);
			}
			m_saved_form = m_saving_form;
			build();
			m_saved_form.clear();
			return apply_outcome{true, result.rescan_incomplete};
		}
	} // namespace

	std::optional<person_path_match> people_person_path(std::string_view path)
	{
		constexpr std::string_view root = "/admin/media/people/";
		if(!path.starts_with(root))
		{
			return std::nullopt;
		}
		auto        rest = path.substr(root.size());
		people_view view{};
		if(rest.starts_with("staff/"))
		{
			view = people_view::staff_person;
			rest.remove_prefix(6);
		}
		else if(rest.starts_with("alumni/"))
		{
			view = people_view::alumni_person;
			rest.remove_prefix(7);
		}
		else
		{
			return std::nullopt;
		}
		// Digits only, short enough not to overflow, and canonical: "01"
		// and "+1" name no page.
		if(rest.empty() || rest.size() > 9 || !std::ranges::all_of(rest, [](char c) { return c >= '0' && c <= '9'; }))
		{
			return std::nullopt;
		}
		const auto index = static_cast<std::size_t>(std::stoul(std::string{rest}));
		if(std::to_string(index) != rest)
		{
			return std::nullopt;
		}
		return person_path_match{view, index};
	}

	std::unique_ptr<Wt::WWidget> make_people_editor(const render_context& ctx, people_view view, std::size_t index)
	{
		if(view == people_view::staff_person || view == people_view::alumni_person)
		{
			// An index that names nobody is the ordinary 404. An unreadable
			// manifest is the screen's own error, not a 404.
			const auto loaded = ctx.manifest.load();
			const auto count =
			  view == people_view::staff_person ? loaded.document.staff.size() : loaded.document.alumni.size();
			if(loaded.errors.empty() && index >= count)
			{
				return nullptr;
			}
		}
		return std::make_unique<people_editor_screen>(ctx, view, index);
	}
} // namespace admin
