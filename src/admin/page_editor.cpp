#include "page_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/Core/observing_ptr.hpp>
#include <Wt/WComboBox.h>
#include <Wt/WImage.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <ranges>
#include <set>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/image_picker.hpp"
#include "admin/editor_widgets.hpp"
#include "admin/media_editor.hpp"
#include "admin/revision_db.hpp"
#include "admin/revocation.hpp"
#include "content/section_types.hpp"
#include "paths.hpp"
#include "widgets/button.hpp"
#include "widgets/form_field.hpp"
#include "widgets/form_checkbox.hpp"
#include "media/media_store.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/scripted_slot.hpp"
#include "widgets/scroll_region.hpp"

namespace admin
{
	namespace
	{
		// The path an editor link points at, and the path the browser shows
		// once a slug is renamed under it.
		std::string editor_path(const std::string& slug)
		{
			return std::format("{}/{}", path_for(screen::pages), slug);
		}

		// Words, never a colour. WCAG 1.4.1, and a screen reader reads nothing
		// at all off a green dot.
		std::string state_word(bool published)
		{
			return published ? "Published" : "Draft";
		}

		// Index into content::section_types for a stored type id, or npos.
		//
		// Deliberately NOT falling back to index 0. An earlier version did, and
		// because the picker's index is what save() writes back, editing a page
		// for any reason at all silently rewrote every unrecognised section to
		// "hero" — the coach need never have touched that section. See
		// build_sections() for what an unrecognised type gets instead.
		std::size_t type_index(const std::string& id)
		{
			for(std::size_t i = 0; i < content::section_types.size(); ++i)
			{
				if(content::section_types[i].id == id)
				{
					return i;
				}
			}
			return std::string::npos;
		}

		// The year an album entry added now is dated: the calendar year in
		// the server's local time, which is the year a coach adding a photo
		// means.
		int current_year()
		{
			const auto local = std::chrono::current_zone()->to_local(std::chrono::system_clock::now());
			return static_cast<int>(std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(local)}.year());
		}

		// ── The pages list ────────────────────────────────────────────────────

		class page_list_screen: public admin_shell
		{
		public:
			explicit page_list_screen(const render_context& ctx);

		private:
			void build();
			void create_page();

			// References, never the render_context itself: that struct is built
			// on the stack by the page controller and lives only for the
			// duration of the render, while these handlers fire long after it
			// has gone. The databases outlive the application session.
			content_db&           m_content;
			// For the sign-in re-check Create runs first (revocation.hpp).
			auth::user_db&        m_users;
			auth::session_data&   m_session;
			std::function<void()> m_on_signed_out;
			Wt::WContainerWidget* m_body{nullptr};
		};

		page_list_screen::page_list_screen(const render_context& ctx):
		  admin_shell{screen::pages, "Pages"},
		  m_content{ctx.content},
		  m_users{ctx.users},
		  m_session{ctx.session},
		  m_on_signed_out{ctx.on_signed_out}
		{
			// Outside m_body on purpose: build() clears m_body, and a message
			// about what just happened must survive the rebuild that happened
			// because of it.
			attach_status("page-list-summary", /*with_live_region=*/false);
			m_body    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void page_list_screen::create_page()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "created"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			// Under the write lock from the read of every slug to the insert,
			// so two presses at once cannot both pick "new-page".
			content_db::transaction_scope scope{m_content};
			const auto                    existing = m_content.load_pages(false);

			std::set<std::string> taken;
			int                   highest_order = 0;
			for(const auto& page: existing)
			{
				taken.insert(page.slug);
				highest_order = std::max(highest_order, page.nav_order);
			}

			// A generated slug still goes through the reserved list. "new-page"
			// is not reserved today, but nothing here should depend on that
			// staying true when someone mounts a new resource prefix.
			const auto reserved = paths::reserved_slugs();

			std::string slug   = "new-page";
			int         suffix = 1;
			while(taken.contains(slug) || reserved.contains(slug))
			{
				++suffix;
				slug = "new-page-" + std::to_string(suffix);
			}

			page_entry created;
			created.slug      = slug;
			created.title     = "Untitled page";
			created.nav_label = "Untitled";
			created.nav_order = highest_order + 1;
			// Draft, always. A page that appears on the live site the instant
			// someone presses "New page" publishes an empty page to the public.
			created.published = false;
			m_content.add_page(created);
			scope.commit();

			report("Created a draft page. Give it a title and a slug, then publish it.");

			// Straight into the editor: the point of the control is to start
			// editing, and a coach left on the list has to find the row they
			// just made.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(editor_path(slug), true);
				return;
			}
			build();
		}

		void page_list_screen::build()
		{
			m_body->clear();

			auto* const intro = m_body->addNew<Wt::WText>();
			intro->setHtmlTagName("p");
			intro->setInline(false);
			set_plain_text(intro, "Every page on the site. Draft pages are visible only to signed-in administrators.");

			auto* const create = ui::add_button(m_body, "New page", ui::button_kind::primary, "new-page");
			create->clicked().connect([this] { create_page(); });

			auto* const rows = ui::add_scrolling_table(m_body, "All pages", {"Slug", "Title", "Navigation order", "State"});

			for(const auto& page: m_content.load_pages(false))
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const slug_cell = row->addNew<Wt::WContainerWidget>();
				slug_cell->setHtmlTagName("td");

				auto* const link =
				  slug_cell->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, editor_path(page.slug)});
				// Format before text: a slug is derived from person-typed text.
				set_plain_text(link, page.slug);
				// Every row's link would otherwise be named by its slug alone,
				// which says nothing about what following it does. The visible
				// text stays inside the accessible name, as WCAG 2.5.3 requires.
				link->setAttributeValue("aria-label", Wt::WString::fromUTF8("Edit " + page.slug));

				add_cell(row, page.title, "page-row-title");
				add_cell(row, std::to_string(page.nav_order), "page-row-order");
				// The word, with a style class beside it for decoration only.
				add_cell(row, state_word(page.published), page.published ? "state state-published" : "state state-draft");
			}
		}

		// ── One page's editor ─────────────────────────────────────────────────

		class page_editor_screen: public admin_shell
		{
		public:
			page_editor_screen(const page_entry& page, const render_context& ctx);

		private:
			// One section's controls. The three content fields are present only
			// when content::uses_field() says this type edits them, so a
			// null control means "this type has no such field" rather than "the
			// field is empty".
			struct section_form
			{
				long long id{0};
				// False when the stored type is not in the registry. The picker
				// then carries an extra "keep it" entry at index 0, and save()
				// shifts by one and writes nothing when that entry is still
				// selected.
				bool       type_known{true};
				form_field ordinal;
				form_field type;
				form_field heading;
				form_field body;
				form_field asset_key;
			};

			void build();
			void build_page_fields(Wt::WContainerWidget* parent, const page_entry& page);
			void build_sections(Wt::WContainerWidget* parent, const std::vector<section_entry>& sections);
			void save();
			void add_section();
			void remove_section(long long section_id);
			void remove_page();

			// A gallery section's album (spec §4): its photos, from a fresh
			// manifest read for whatever the album field names now, and Add
			// image to this album, which writes a gallery entry straight
			// away — outside the page's Save, as every gallery-entry edit is.
			void build_album(Wt::WContainerWidget* block, const std::string& prefix, Wt::WFormWidget* album_field,
			                 int ordinal);
			void render_album_photos(Wt::WContainerWidget* list, const std::string& album);
			void open_album_picker(Wt::WFormWidget* album_field, Wt::WContainerWidget* list);
			void build_album_step(const picker_review& step, const std::string& key,
			                      const Wt::Core::observing_ptr<Wt::WFormWidget>& album_field,
			                      const std::shared_ptr<std::string>& added_to);

			// See page_list_screen: references to the stores, never to the
			// render_context, which is a stack temporary.
			content_db&           m_content;
			revision_db&          m_revisions;
			auth::user_db&        m_users;
			// render_context's own sign-out callback, copied by value the way
			// members_section copies it. The two delete handlers need it
			// because a press by an account that has since been REMOVED must
			// end the session rather than merely refuse — see revocation.hpp.
			std::function<void()> m_on_signed_out;
			auth::session_data&   m_session;

			long long m_page_id{0};

			Wt::WText*            m_title_text{nullptr};
			Wt::WContainerWidget* m_body{nullptr};

			form_field                m_slug;
			form_field                m_title;
			form_field                m_nav_label;
			form_field                m_meta_description;
			form_field                m_nav_order;
			form_field                m_published;
			std::vector<section_form> m_sections;

			// A COPY of the context, for media_editor_screen's m_ctx reason:
			// the image picker's handlers fire long after the render that
			// built this screen has returned.
			render_context            m_ctx;
			// One picker for every image-key field here, outside m_body,
			// which build() clears.
			ui::modal_dialog*         m_picker{nullptr};
		};

		page_editor_screen::page_editor_screen(const page_entry& page, const render_context& ctx):
		  admin_shell{screen::pages, "Edit page"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_users{ctx.users},
		  m_on_signed_out{ctx.on_signed_out},
		  m_session{ctx.session},
		  m_page_id{page.id},
		  m_ctx{ctx}
		{
			// The <h1> is the shell's and says only "Edit page"; this says which
			// page. A title is person-typed text, so it goes through the
			// plain-format-first path — the same ordering the stored value
			// depends on.
			//
			// Deliberately left empty here: build() fills it, and setting it in
			// both places would mean the second call always ran against an
			// already-Plain widget. That masks a reversed ordering in the first
			// one completely — which is exactly what happened when this was
			// written, and the mutation test caught it only because the ctor's
			// copy was removed.
			m_title_text = body()->addNew<Wt::WText>();
			m_title_text->setHtmlTagName("h2");
			m_title_text->setInline(false);
			m_title_text->setStyleClass("admin-entity-title");

			// Both live outside m_body, which build() clears: a message about
			// what just happened must survive the rebuild it triggered.
			attach_status("page-editor-summary");
			status().live()->setId("page-editor-live");

			m_body   = body()->addNew<Wt::WContainerWidget>();
			m_picker = body()->addNew<ui::modal_dialog>("picker-dialog", "Choose an image");
			build();
		}

		void page_editor_screen::build()
		{
			m_body->clear();
			m_sections.clear();

			const auto page = m_content.find_page_by_id(m_page_id);
			if(!page.has_value())
			{
				// Deleted underneath this editor, by another coach or by this
				// one in another tab. Saying so beats a form whose every write
				// silently fails.
				auto* const gone = m_body->addNew<Wt::WText>();
				gone->setHtmlTagName("p");
				gone->setInline(false);
				set_plain_text(gone, "This page no longer exists.");
				return;
			}

			set_plain_text(m_title_text, page->title);
			build_page_fields(m_body, *page);
			build_sections(m_body, m_content.load_sections(m_page_id));
		}

		void page_editor_screen::build_page_fields(Wt::WContainerWidget* parent, const page_entry& page)
		{
			auto* const heading = parent->addNew<Wt::WText>();
			heading->setHtmlTagName("h3");
			heading->setInline(false);
			set_plain_text(heading, "Page details");

			auto* const form = parent->addNew<Wt::WContainerWidget>();
			// Deliberately a <div>, not a <form>. Wt's progressive-bootstrap
			// fallback already wraps the page body in an auto-generated
			// <form id="Wt-form">, and HTML5 forbids nesting one inside
			// another — browsers drop the inner start tag while parsing, which
			// desyncs the DOM from the one Wt's bootstrap script assumes it
			// built. See widgets/contact_form_section.cpp for the full account.
			form->setStyleClass("admin-form page-fields");

			m_slug  = add_form_field(form, "page-slug", "Slug", std::make_unique<Wt::WLineEdit>(), true);
			m_title = add_form_field(form, "page-title", "Title", std::make_unique<Wt::WLineEdit>(), true);
			m_nav_label =
			  add_form_field(form, "page-nav-label", "Navigation label", std::make_unique<Wt::WLineEdit>(), false);
			m_meta_description =
			  add_form_field(form, "page-meta-description", "Meta description", std::make_unique<Wt::WTextArea>(), false);
			m_nav_order =
			  add_form_field(form, "page-nav-order", "Navigation order", std::make_unique<Wt::WLineEdit>(), false);
			// type=number is a native input attribute, so the field still
			// constrains input with JavaScript off; nothing here depends on a
			// script to validate it.
			m_nav_order.control->setAttributeValue("type", "number");
			// The state is a labelled checkbox, so the control's accessible name
			// is the word "Published" — never a colour and never a bare dot.
			m_published = add_form_field(form, "page-published", "Published", std::make_unique<ui::form_checkbox>(), false);

			m_slug.control->setValueText(Wt::WString::fromUTF8(page.slug));
			m_title.control->setValueText(Wt::WString::fromUTF8(page.title));
			m_nav_label.control->setValueText(Wt::WString::fromUTF8(page.nav_label));
			m_meta_description.control->setValueText(Wt::WString::fromUTF8(page.meta_description));
			m_nav_order.control->setValueText(std::to_string(page.nav_order));
			dynamic_cast<Wt::WCheckBox*>(m_published.control)->setChecked(page.published);

			auto* const actions = parent->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const save_button = ui::add_button(actions, "Save", ui::button_kind::primary, "save-page");
			save_button->clicked().connect([this] { save(); });

			// Not offered at all to a session that may no longer edit this
			// site's content. handle_path refreshes before every internal
			// navigation, so this reads the account's CURRENT authority —
			// and remove_page() re-reads the row itself for the press that
			// beats the next navigation to it.
			if(!may_edit_content(m_session))
			{
				return;
			}

			auto* const delete_button = ui::add_button(actions, "Delete page", ui::button_kind::destructive, "delete-page");
			delete_button->clicked().connect([this] { remove_page(); });
		}

		void page_editor_screen::build_sections(Wt::WContainerWidget* parent, const std::vector<section_entry>& sections)
		{
			auto* const heading = parent->addNew<Wt::WText>();
			heading->setHtmlTagName("h3");
			heading->setInline(false);
			set_plain_text(heading, "Sections");

			for(const auto& section: sections)
			{
				const auto* const info  = content::find_section_type(section.type);
				const auto        known = type_index(section.type);

				// Keyed on the row id, not on the ordinal. The ordinal is what a
				// coach types into the reorder field, so ordinal-keyed ids move
				// from one section to another on every reorder — which would
				// leave an e2e selector, or a <label for>, quietly addressing a
				// different section than the one it was written against. Two
				// sections briefly sharing an ordinal would also emit two
				// elements with the same id.
				const auto prefix = "section-" + std::to_string(section.id);

				auto* const block = parent->addNew<Wt::WContainerWidget>();
				block->setHtmlTagName("section");
				block->setStyleClass("admin-form section-block");

				auto* const block_heading = block->addNew<Wt::WText>();
				block_heading->setHtmlTagName("h4");
				block_heading->setInline(false);
				set_plain_text(block_heading,
				               "Section " + std::to_string(section.ordinal) + " — " +
				                 (info != nullptr ? std::string{info->label} : "type not recognized"));

				section_form fields;
				fields.id = section.id;

				fields.ordinal =
				  add_form_field(block, prefix + "-ordinal", "Order", std::make_unique<Wt::WLineEdit>(), false);
				fields.ordinal.control->setAttributeValue("type", "number");
				fields.ordinal.control->setValueText(std::to_string(section.ordinal));

				auto picker = std::make_unique<Wt::WComboBox>();
				if(info == nullptr)
				{
					// The picker's index is what save() writes back, so a type
					// this build does not know cannot simply be shown as the
					// first entry: editing the page title alone would then
					// rewrite the section to "hero", untouched and unasked.
					// This entry is index 0, is what the picker starts on, and
					// save() treats it as "leave the type alone".
					//
					// Reachable through ordinary use, not just registry churn:
					// seed_loader.cpp rejects only an EMPTY type and never
					// consults the registry, so a typo in content/*.json seeds
					// an unknown type — and tier-1 content seeds only once, so
					// correcting the JSON afterwards changes nothing.
					picker->addItem("Keep unrecognized type (" + section.type + ")");

					auto* const notice = block->addNew<Wt::WText>();
					notice->setHtmlTagName("p");
					notice->setInline(false);
					notice->setStyleClass("field-help section-unknown-type");
					set_plain_text(notice,
					               "This section's type, '" + section.type +
					                 "', is not one this site can render, so the section shows nothing on the page. "
					                 "Its type is left alone unless you choose a different one below.");
				}

				// Straight off the registry, so a type added there is
				// selectable here without touching this file — which is the
				// point of having a registry rather than a chain of string
				// comparisons.
				for(const auto& option: content::section_types)
				{
					picker->addItem(std::string{option.label});
				}
				// An unrecognised type puts its own entry at index 0 and starts
				// there; save() undoes the offset.
				picker->setCurrentIndex(info != nullptr ? static_cast<int>(known) : 0);
				fields.type       = add_form_field(block, prefix + "-type", "Type", std::move(picker), true);
				fields.type_known = info != nullptr;

				// Only the fields this type actually edits. A staff section
				// offered a body field invites a coach to type copy that
				// appears nowhere: staff renders from the media store and never
				// reads Section.body.
				//
				// An unrecognised type renders none of them: nothing knows which
				// columns it reads, and the stored values are left untouched
				// rather than guessed at. Choosing a real type and saving brings
				// that type's fields back, with the stored heading and body
				// still in place.
				const auto& type_info = info != nullptr ? *info : content::section_types.front();

				if(info != nullptr && content::uses_field(type_info, content::section_field::heading))
				{
					fields.heading =
					  add_form_field(block, prefix + "-heading", "Heading", std::make_unique<Wt::WLineEdit>(), false);
					fields.heading.control->setValueText(Wt::WString::fromUTF8(section.heading));
				}

				if(info != nullptr && content::uses_field(type_info, content::section_field::body))
				{
					fields.body =
					  add_form_field(block, prefix + "-body", "Body", std::make_unique<Wt::WTextArea>(), false);
					fields.body.control->setValueText(Wt::WString::fromUTF8(section.body));
				}

				if(info != nullptr && content::uses_field(type_info, content::section_field::asset_key))
				{
					// The label comes from the registry, not from the column
					// name. `gallery` overloads asset_key to name an ALBUM,
					// which it hands to media_db::load_album; calling that field
					// "Asset key" would be actively misleading, and a real asset
					// key typed into it yields an empty gallery with no error.
					const auto asset_id = prefix + "-asset-key";
					fields.asset_key    = add_form_field(block,
                                            asset_id,
                                            std::string{type_info.asset_key_label},
                                            std::make_unique<Wt::WLineEdit>(),
                                            false);
					fields.asset_key.control->setValueText(Wt::WString::fromUTF8(section.asset_key));

					// Through add_paragraph rather than a hand-rolled WText:
					// setInline(false) alone emits a bare <div>, which is not what
					// a screen reader's "next paragraph" command moves to. See
					// editor_widgets.hpp.
					auto* const help = add_paragraph(block, std::string{type_info.asset_key_help}, "field-help");
					help->setId(asset_id + "-help");
					// add_form_field already pointed aria-describedby at the
					// error element; both ids have to be listed or naming the
					// help text silently unnames the error.
					fields.asset_key.control->setAttributeValue("aria-describedby",
					                                            asset_id + "-help " + asset_id + "-error");

					// Only where the key names an image: a gallery's is an
					// album name, and choosing an image there would put an
					// image key where an album belongs.
					if(content::section_asset_key_is_image(section.type))
					{
						add_choose_image_button(block, *m_picker, m_ctx, fields.asset_key,
						                        "Image for section " + std::to_string(section.ordinal) + " of " +
						                          m_title_text->text().toUTF8(),
						                        [this](const std::string& message) { announce(message); });
					}

					// From the SAVED type, like every field here: a section
					// switched to gallery in the dropdown gets these once the
					// page is saved and rebuilt, not before.
					if(info != nullptr && info->id == "gallery")
					{
						build_album(block, prefix, fields.asset_key.control, section.ordinal);
					}
				}

				// The same guard the page's own Delete carries, on the other
				// control that destroys content. Two handlers, two guards:
				// one added and the other forgotten is the likeliest way this
				// ships half-done, which is why a single test presses both.
				if(!may_edit_content(m_session))
				{
					m_sections.push_back(fields);
					continue;
				}

				auto* const remove = ui::add_button(block, "Delete section", ui::button_kind::destructive, prefix + "-delete");
				// Every section's button would otherwise share one accessible
				// name, and a screen-reader user tabbing the page hears nothing
				// that says which section they are about to delete.
				remove->setAttributeValue("aria-label", "Delete section " + std::to_string(section.ordinal));
				const auto target = section.id;
				remove->clicked().connect([this, target] { remove_section(target); });

				m_sections.push_back(fields);
			}

			auto* const add_block = parent->addNew<Wt::WContainerWidget>();
			add_block->setStyleClass("admin-actions");
			auto* const add = ui::add_button(add_block, "Add section", ui::button_kind::secondary, "add-section");
			add->clicked().connect([this] { add_section(); });
		}

		void page_editor_screen::build_album(Wt::WContainerWidget* const block,
		                                     const std::string&          prefix,
		                                     Wt::WFormWidget* const      album_field,
		                                     const int                   ordinal)
		{
			auto* const album = block->addNew<Wt::WContainerWidget>();
			album->setStyleClass("album-photos");
			add_heading(album, "h5", "Photos in this album");

			auto* const list = album->addNew<Wt::WContainerWidget>();
			list->setId(prefix + "-album-photos");
			render_album_photos(list, trim(album_field->valueText().toUTF8()));
			// The album the field names NOW, so a typed name shows what that
			// album already holds before anything is added to it.
			// It reads the image list on the server: the sign-in first, and
			// nothing after a sign-out.
			album_field->changed().connect(list,
			                               [this, list, album_field]
			                               {
				                               if(refresh_actor(m_users, m_session, m_on_signed_out) ==
				                                  actor_state::signed_out)
				                               {
					                               return;
				                               }
				                               render_album_photos(list, trim(album_field->valueText().toUTF8()));
			                               });

			auto* const actions = album->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			// The editor's own render rule for a control that changes content.
			if(may_edit_content(m_session))
			{
				actions->addNew<ui::scripted_slot>(
				  [this, prefix, album_field, list, ordinal](Wt::WContainerWidget* const host)
				  {
					  auto* const add = ui::add_button(host, "Add image to this album", ui::button_kind::secondary, prefix + "-album-add");
					  add->setAttributeValue("aria-haspopup", "dialog");
					  // The visible words first (WCAG 2.5.3), then which section:
					  // a page of galleries has one of these per section.
					  add->setAttributeValue("aria-label",
					                         "Add image to this album: section " + std::to_string(ordinal));
					  add->clicked().connect([this, album_field, list] { open_album_picker(album_field, list); });
				  },
				  [](Wt::WContainerWidget* const host)
				  {
					  add_paragraph(host,
					                "Adding an image to this album needs JavaScript, which is off in this browser. "
					                "Add it on the Media screen instead.",
					                "script-needed field-help");
				  });
			}

			auto* const edit = actions->addNew<Wt::WAnchor>(
			  Wt::WLink{Wt::LinkType::InternalPath, std::string{path_for(screen::media)}});
			edit->setId(prefix + "-album-edit-link");
			set_plain_text(edit, "Edit captions and order");
		}

		void page_editor_screen::render_album_photos(Wt::WContainerWidget* const list, const std::string& album)
		{
			list->clear();
			if(album.empty())
			{
				add_paragraph(list, "Name the album above to see its photos.", "field-help");
				return;
			}

			// A fresh read every time: an add from this screen, or an edit on
			// /admin/media in another tab, shows here on the next render.
			const auto loaded = m_ctx.manifest.load();
			if(loaded.parse_failed)
			{
				add_paragraph(list,
				              "The image list (media/manifest.json) could not be read, so this album's photos cannot "
				              "be shown. Open Media to see what is wrong with it.");
				return;
			}

			std::vector<media_item_entry> items;
			for(const auto& item: loaded.document.media_items)
			{
				if(item.album == album)
				{
					items.push_back(item);
				}
			}
			if(items.empty())
			{
				add_paragraph(list, "No photos in this album yet.");
				return;
			}
			// Album order, as the public gallery shows it.
			std::ranges::stable_sort(items, {}, &media_item_entry::ordinal);

			auto* const rows = list->addNew<Wt::WContainerWidget>();
			rows->setHtmlTagName("ul");
			rows->setStyleClass("worklist-list");
			for(const auto& item: items)
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("li");
				row->setStyleClass("worklist-row");

				const auto asset = std::ranges::find(loaded.document.assets, item.asset_key, &asset_entry::key);
				if(asset != loaded.document.assets.end() && !media::is_pending_path(asset->path))
				{
					// The image's own alt text: the picture is what this list
					// is about, so it is what a screen reader should hear.
					auto* const thumb = row->addNew<Wt::WImage>(
					  Wt::WLink{Wt::LinkType::Url, std::string{paths::media_prefix} + asset->path},
					  Wt::WString::fromUTF8(asset->alt_text));
					thumb->setStyleClass("worklist-thumb");
					thumb->setAttributeValue("width", "44");
					thumb->setAttributeValue("height", "44");
					thumb->setAttributeValue("loading", "lazy");
				}
				else
				{
					// No public address yet (an unfinished upload), or no
					// image under the key at all: words, never a broken image.
					add_text(row, "No picture", "worklist-badge");
				}

				auto* const details = row->addNew<Wt::WContainerWidget>();
				details->setStyleClass("worklist-details");
				add_text(details, item.asset_key, "worklist-key");
				if(!item.caption.empty())
				{
					add_text(details, item.caption, "worklist-meta");
				}
			}
		}

		void page_editor_screen::open_album_picker(Wt::WFormWidget* const album_field, Wt::WContainerWidget* const list)
		{
			// The sign-in first, as every press that sends server data:
			// signed out, the tab is already on /members and nothing below
			// may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			const auto album = trim(album_field->valueText().toUTF8());
			if(album.empty())
			{
				report("Name the album first");
				return;
			}

			// Both live in m_body, which a build() clears. The popup is modal,
			// so nothing should rebuild the editor while it is open — but a
			// pointer that knows when its widget has gone costs nothing.
			const Wt::Core::observing_ptr<Wt::WFormWidget>      field{album_field};
			const Wt::Core::observing_ptr<Wt::WContainerWidget> photos{list};
			// Set by Add to album: the album the entry was written to, and
			// what an upload's SVG cleaner removed.
			auto added_to = std::make_shared<std::string>();
			auto removed  = std::make_shared<std::string>();

			open_image_picker(
			  *m_picker, m_ctx,
			  {.title       = "Add an image to " + album,
			   // Empty: an adopt suggests its key from the filename, and the
			   // field here names an album, never an image.
			   .prefill_key = {},
			   .removed     = [removed](const std::string& sentence) { *removed = sentence; },
			   .finish_step = [this, field, added_to](const picker_review& step, const std::string& key)
			   {
				   build_album_step(step, key, field, added_to);
			   }},
			  [this, photos, added_to, removed](const std::string& key)
			  {
				  if(added_to->empty())
				  {
					  return;
				  }
				  if(photos)
				  {
					  render_album_photos(photos.get(), *added_to);
				  }
				  auto message = "Added " + key + " to " + *added_to +
				                 ". It's on the site now; the page's Save isn't needed for this.";
				  if(!removed->empty())
				  {
					  message += " " + *removed;
				  }
				  announce(message);
			  });
		}

		void page_editor_screen::build_album_step(const picker_review&                            step,
		                                          const std::string&                              key,
		                                          const Wt::Core::observing_ptr<Wt::WFormWidget>& album_field,
		                                          const std::shared_ptr<std::string>&             added_to)
		{
			// Gone only if the editor was rebuilt under a modal popup.
			constexpr std::string_view rebuilt =
			  "The page editor was reloaded while this was open, so nothing was added. Close this and try again.";
			auto* const host = step.host;
			if(!album_field)
			{
				ui::add_paragraph(host, rebuilt);
				return;
			}
			const auto album = trim(album_field->valueText().toUTF8());

			if(step.key_is_new)
			{
				// The upload or adopt has already happened: closing from here
				// leaves a listed image nothing uses, which the dashboard's
				// Unused list shows. Saying so is what makes that no surprise.
				add_paragraph(host, key + " is now in the image list. Add it to " + album + "?")
				  ->setId("album-step-lead");
				// Here, not only in the announcement after Add to album: a
				// Close from this step would otherwise never say it.
				if(!step.removed.empty())
				{
					add_paragraph(host, step.removed)->setId("album-step-removed");
				}
			}

			const auto loaded = m_ctx.manifest.load();
			const auto asset  = std::ranges::find(loaded.document.assets, key, &asset_entry::key);
			if(asset != loaded.document.assets.end() && !media::is_pending_path(asset->path))
			{
				auto* const picture =
				  host->addNew<Wt::WImage>(Wt::WLink{Wt::LinkType::Url, std::string{paths::media_prefix} + asset->path},
				                           Wt::WString::fromUTF8(asset->alt_text));
				picture->setId("album-step-picture");
				picture->setStyleClass("album-step-picture");
			}
			else
			{
				add_paragraph(host, "There is no picture of " + key + " to show yet.", "field-help");
			}

			auto* const form = host->addNew<Wt::WContainerWidget>();
			form->setStyleClass("admin-form");
			const auto caption =
			  add_form_field(form, "album-caption", "Caption", std::make_unique<Wt::WLineEdit>(), false);

			auto* const actions = host->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const back = ui::add_button(actions, "Back", ui::button_kind::secondary, "album-step-back");
			back->clicked().connect(step.back);

			auto* const add = ui::add_button(actions, "Add to album", ui::button_kind::primary, "album-step-add");
			add->clicked().connect(
			  [this, step, key, album_field, caption, added_to, rebuilt]
			  {
				  if(!album_field)
				  {
					  step.report(std::string{rebuilt});
					  return;
				  }
				  // The actor as the database has it now, like every admin write.
				  if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out, "added");
				     !refusal.empty())
				  {
					  step.report(refusal);
					  return;
				  }
				  // The field's value at this click, trimmed: the dialog is
				  // modal, so it is the one the step was opened on.
				  const auto album_now = trim(album_field->valueText().toUTF8());
				  const auto error     = add_gallery_entry(m_ctx, key, album_now,
				                                           trim(caption.control->valueText().toUTF8()), current_year());
				  if(!error.empty())
				  {
					  step.report(error);
					  return;
				  }
				  *added_to = album_now;
				  step.confirm();
			  });
		}

		void page_editor_screen::save()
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
			clear_field_error(m_slug);
			clear_field_error(m_title);

			const auto current = m_content.find_page_by_id(m_page_id);
			if(!current.has_value())
			{
				report("This page no longer exists, so nothing was saved.");
				build();
				return;
			}

			const auto slug  = trim(m_slug.control->valueText().toUTF8());
			const auto title = trim(m_title.control->valueText().toUTF8());

			if(slug.empty())
			{
				set_field_error(m_slug, "A page needs a slug.");
				report("The page was not saved: it needs a slug.");
				return;
			}

			// The same check seed_loader.cpp applies at seed time, re-run here
			// because the CMS is now the OTHER way a slug can be set. Wt's
			// built-in httpd answers under a mounted resource's or a static
			// directory's prefix before the request reaches the application, so
			// a page slugged "admin" or "asset" is unreachable however it got
			// there — silently, with no redirect.
			if(paths::reserved_slugs().contains(slug))
			{
				set_field_error(m_slug, "'/" + slug + "/' is reserved by the site and cannot be a page slug.");
				report("The page was not saved: '" + slug + "' is a reserved path prefix.");
				return;
			}

			// slugify is what derived every existing slug, so anything it would
			// change is something no URL can carry — a slash above all, which
			// would make the path parse as two segments and never reach the
			// page.
			if(paths::slugify(slug) != slug)
			{
				set_field_error(m_slug, "Use lowercase letters, digits and hyphens only.");
				report("The page was not saved: a slug may contain lowercase letters, digits and hyphens only.");
				return;
			}

			if(title.empty())
			{
				set_field_error(m_title, "A page needs a title.");
				report("The page was not saved: it needs a title.");
				return;
			}

			// One transaction, holding the write lock from its start, for the
			// slug check and every write after it. Nothing in the schema
			// enforces slug uniqueness, and find_page() resolves a slug through
			// Dbo's resultValue(), which THROWS on a multi-row result rather
			// than picking one: a duplicate takes BOTH pages down with a 500,
			// and the only way back is an edit to a database this UI would also
			// refuse to open. Checked in a transaction of its own, two saves
			// could each pass it before either wrote; under the lock the second
			// sees the first's slug. And one transaction means a failure part
			// way leaves the page as it was, never saved with its sections
			// half-written. The revision is recorded after it commits:
			// revision_db is a separate connection, and recording from inside
			// the scope would wait on a lock this thread holds.
			enum class outcome
			{
				saved,
				gone,
				slug_taken
			};
			auto                         result = outcome::saved;
			std::optional<page_snapshot> before;
			page_entry                   updated;
			{
				content_db::transaction_scope scope{m_content};

				const auto locked = m_content.find_page_by_id(m_page_id);
				if(!locked.has_value())
				{
					result = outcome::gone;
				}
				else if(std::ranges::any_of(m_content.load_pages(false), [&](const page_entry& other)
				                            { return other.id != m_page_id && other.slug == slug; }))
				{
					result = outcome::slug_taken;
				}
				else
				{
					// Snapshot the state BEFORE the write. A revision records
					// what the page used to be, so reverting to it restores that
					// state; snapshotting after would make every revision a copy
					// of the thing it is supposed to undo.
					before.emplace(page_snapshot{*locked, m_content.load_sections(m_page_id)});

					updated                  = *locked;
					updated.slug             = slug;
					updated.title            = title;
					updated.nav_label        = trim(m_nav_label.control->valueText().toUTF8());
					updated.meta_description = m_meta_description.control->valueText().toUTF8();
					updated.nav_order = parse_int(m_nav_order.control->valueText().toUTF8(), locked->nav_order);
					updated.published = dynamic_cast<Wt::WCheckBox*>(m_published.control)->isChecked();
					m_content.update_page(updated);

				// Written from what the database says this page's sections are, not
				// from what the form claims. content_db::update_section copies
				// page_id straight off the entry, so a section id that is not on
				// this page must never reach it — matching against this list is
				// what stops a stale or crafted id reparenting someone else's
				// section, and the assignment below is the second half of the same
				// guard.
				auto stored = m_content.load_sections(m_page_id);

				for(const auto& fields: m_sections)
				{
					const auto found =
					  std::ranges::find_if(stored, [&](const section_entry& s) { return s.id == fields.id; });
					if(found == stored.end())
					{
						// Deleted underneath this editor. Silently skipped rather
						// than re-created: an update must never turn into an insert.
						continue;
					}

					section_entry entry = *found;
					// The editor knows which page it is editing. Never the form.
					entry.page_id = m_page_id;
					entry.ordinal = parse_int(fields.ordinal.control->valueText().toUTF8(), entry.ordinal);

					// An unrecognised type's picker carries its own "keep it" entry
					// at index 0, so a registry index here is one lower. Leaving the
					// selection there writes no type at all — which is the whole
					// point: a page edited for an unrelated reason must not silently
					// rewrite a section this build happens not to recognise.
					const auto index  = dynamic_cast<Wt::WComboBox*>(fields.type.control)->currentIndex();
					const auto chosen = fields.type_known ? index : index - 1;
					if(chosen >= 0 && static_cast<std::size_t>(chosen) < content::section_types.size())
					{
						entry.type = std::string{content::section_types.at(static_cast<std::size_t>(chosen)).id};
					}

					// A field this type does not edit keeps whatever it held. The
					// control is absent, so there is no value to read, and blanking
					// the column on every save would throw away a heading the
					// moment someone flipped a section to a type without one and
					// back again.
					if(fields.heading.control != nullptr)
					{
						entry.heading = fields.heading.control->valueText().toUTF8();
					}
					if(fields.body.control != nullptr)
					{
						entry.body = fields.body.control->valueText().toUTF8();
					}
					if(fields.asset_key.control != nullptr)
					{
						entry.asset_key = trim(fields.asset_key.control->valueText().toUTF8());
					}

					m_content.update_section(entry);
				}

				// Ordinals are typed by hand, so a save leaves gaps and ties behind.
				// Renumbering to 1..n is what keeps the next round's arithmetic
				// predictable.
				m_content.renumber_sections(m_page_id);

					scope.commit();
				}
			}
			if(result == outcome::gone)
			{
				report("This page no longer exists, so nothing was saved.");
				build();
				return;
			}
			if(result == outcome::slug_taken)
			{
				set_field_error(m_slug, "Another page already uses that slug.");
				report("The page was not saved: another page already uses the slug '" + slug + "'.");
				return;
			}

			const auto          saved = m_content.find_page_by_id(m_page_id);
			const page_snapshot after{saved.value_or(updated), m_content.load_sections(m_page_id)};

			const auto summary = describe_page_change(*before, after);
			m_revisions.record(entity_kind::page, m_page_id, to_json(*before), m_session.user_id, summary);

			// The browser's URL still names the old slug after a rename, and a
			// refresh on it would 404. emitChange is false: this is the same
			// screen, already showing the saved state, so re-routing would
			// destroy and rebuild the widget tree from inside its own handler.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr && before->page.slug != after.page.slug)
			{
				app->setInternalPath(editor_path(after.page.slug), false);
			}

			announce("Saved. " + summary);
			build();
		}

		void page_editor_screen::add_section()
		{
			// The sign-in first, as every admin write: signed out, the tab is
			// already on /members and nothing below may run.
			if(refresh_actor(m_users, m_session, m_on_signed_out) == actor_state::signed_out)
			{
				return;
			}
			// Still signed in is not still permitted: a demotion since the render
			// leaves the account present and the write refused.
			if(const auto refusal = content_write_refusal(m_session, "added"); !refusal.empty())
			{
				report(refusal);
				return;
			}
			const auto existing = m_content.load_sections(m_page_id);

			section_entry created;
			created.page_id = m_page_id;
			created.ordinal = static_cast<int>(existing.size()) + 1;
			// The first registry entry, not a hardcoded "text": the registry is
			// the only list of types that exists, and a default naming a type
			// that has been removed from it would render nothing.
			created.type = std::string{content::section_types.front().id};
			m_content.add_section(created);

			announce("Added a section. Choose its type and press Save.");
			build();
		}

		void page_editor_screen::remove_section(long long section_id)
		{
			// The actor's ROW, re-read here and nowhere earlier — see
			// remove_page() below, and revocation.hpp.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			// Scoped to this page's sections, for the same reason save() is:
			// delete_section matches on id alone, so an id from elsewhere would
			// delete another page's section.
			const auto stored = m_content.load_sections(m_page_id);
			const auto found =
			  std::ranges::find_if(stored, [&](const section_entry& s) { return s.id == section_id; });
			if(found == stored.end())
			{
				report("That section no longer exists.");
				build();
				return;
			}

			const auto current = m_content.find_page_by_id(m_page_id);
			if(!current.has_value())
			{
				report("This page no longer exists.");
				build();
				return;
			}

			// Before the write, as everywhere else: the revision has to hold
			// the section that is about to stop existing, or the delete is
			// unrevertable.
			const page_snapshot before{*current, stored};

			m_content.delete_section(section_id);
			m_content.renumber_sections(m_page_id);

			const auto summary = "Deleted section " + std::to_string(found->ordinal) + " (" + found->type + ")";
			m_revisions.record(entity_kind::page, m_page_id, to_json(before), m_session.user_id, summary);

			announce(summary + ".");
			build();
		}

		void page_editor_screen::remove_page()
		{
			// The actor's ROW, re-read here and nowhere earlier. delete_page
			// cascades to every section, and the only way back is the
			// revision this handler is about to record, so the authority it
			// runs on must come from the database and not from the render
			// that built the button.
			if(const auto refusal = content_delete_refusal(m_users, m_session, m_on_signed_out); !refusal.empty())
			{
				build();
				report(refusal);
				return;
			}

			const auto current = m_content.find_page_by_id(m_page_id);
			if(!current.has_value())
			{
				report("This page no longer exists.");
				build();
				return;
			}

			// The last chance to record what the page was: delete_page cascades
			// to its sections, so after this call there is nothing left to
			// snapshot.
			const page_snapshot before{*current, m_content.load_sections(m_page_id)};
			const auto          summary = "Deleted the page '" + current->slug + "'";

			m_content.delete_page(m_page_id);
			m_revisions.record(entity_kind::page, m_page_id, to_json(before), m_session.user_id, summary);

			if(auto* const app = Wt::WApplication::instance(); app != nullptr)
			{
				app->setInternalPath(std::string{paths::admin_path} + "/pages", true);
				return;
			}
			report(summary + ".");
			build();
		}
	} // namespace

	std::string describe_page_change(const page_snapshot& before, const page_snapshot& after)
	{
		std::vector<std::string> changed;

		// Lowercase field names, and the same words the editor's labels use, so
		// a history row reads as a sentence about the form someone filled in.
		note_if_changed(changed, before.page.slug, after.page.slug, "slug");
		note_if_changed(changed, before.page.title, after.page.title, "title");
		note_if_changed(changed, before.page.nav_label, after.page.nav_label, "nav label");
		note_if_changed(changed, before.page.meta_description, after.page.meta_description, "meta description");
		note_if_changed(changed, before.page.nav_order, after.page.nav_order, "nav order");
		if(before.page.published != after.page.published)
		{
			// The word either way — the history screen is text, and "published:
			// false" is not something a colour can say.
			changed.emplace_back(after.page.published ? "published (now live)" : "published (now a draft)");
		}

		if(before.sections.size() != after.sections.size())
		{
			changed.emplace_back("sections (" + std::to_string(before.sections.size()) + " to " +
			                     std::to_string(after.sections.size()) + ")");
		}
		else
		{
			for(std::size_t i = 0; i < before.sections.size(); ++i)
			{
				const auto& b = before.sections[i];
				const auto& a = after.sections[i];
				if(b.id != a.id || b.ordinal != a.ordinal || b.type != a.type || b.heading != a.heading ||
				   b.body != a.body || b.asset_key != a.asset_key)
				{
					changed.emplace_back("section content");
					break;
				}
			}
		}

		if(changed.empty())
		{
			// Never empty. A save that changed nothing is worth seeing: it is
			// the answer to "I edited this, why does it still look wrong".
			return "Saved with no changes";
		}

		std::string out = "Changed ";
		for(std::size_t i = 0; i < changed.size(); ++i)
		{
			if(i > 0)
			{
				out += i + 1 == changed.size() ? " and " : ", ";
			}
			out += changed[i];
		}
		return out;
	}

	std::unique_ptr<Wt::WWidget> make_page_list(const render_context& ctx)
	{
		return std::make_unique<page_list_screen>(ctx);
	}

	std::unique_ptr<Wt::WWidget> make_page_editor(const std::string& slug, const render_context& ctx)
	{
		const auto page = ctx.content.find_page(slug);
		if(!page.has_value())
		{
			return nullptr;
		}
		return std::make_unique<page_editor_screen>(*page, ctx);
	}
} // namespace admin
