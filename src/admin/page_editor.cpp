#include "page_editor.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WComboBox.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WTextArea.h>

#include <algorithm>
#include <charconv>
#include <set>
#include <string>
#include <vector>

#include "admin/admin_shell.hpp"
#include "admin/revision_db.hpp"
#include "content/section_types.hpp"
#include "paths.hpp"
#include "widgets/form_field.hpp"

namespace admin
{
	namespace
	{
		// The path an editor link points at, and the path the browser shows
		// once a slug is renamed under it.
		std::string editor_path(const std::string& slug)
		{
			return "/admin/pages/" + slug;
		}

		std::string trim(const std::string& text)
		{
			const auto first = text.find_first_not_of(" \t\r\n");
			if(first == std::string::npos)
			{
				return {};
			}
			const auto last = text.find_last_not_of(" \t\r\n");
			return text.substr(first, last - first + 1);
		}

		// from_chars rather than stoi: an ordinal field is free text a coach
		// types, and stoi throws on "" and on "abc". A malformed ordinal must
		// leave the stored value alone, not abort the save.
		int parse_int(const std::string& text, int fallback)
		{
			const auto trimmed = trim(text);
			int        value   = 0;
			const auto begin   = trimmed.data();
			const auto end     = begin + trimmed.size();
			const auto result  = std::from_chars(begin, end, value);
			if(result.ec != std::errc{} || result.ptr != end)
			{
				return fallback;
			}
			return value;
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

		void set_plain_text(Wt::WText* text, const std::string& value)
		{
			// Format BEFORE text, always. WText sanitises inside setText()
			// against whatever format is current at that instant, so the
			// reverse order escapes nothing and silently drops flagged markup
			// from the string it stores. See widgets/form_field.hpp; this
			// branch's predecessor shipped the wrong order four times.
			text->setTextFormat(Wt::TextFormat::Plain);
			text->setText(Wt::WString::fromUTF8(value));
		}

		Wt::WText* add_cell(Wt::WContainerWidget* row, const std::string& value, const std::string& style)
		{
			auto* const cell = row->addNew<Wt::WContainerWidget>();
			cell->setHtmlTagName("td");
			auto* const text = cell->addNew<Wt::WText>();
			text->setStyleClass(style);
			set_plain_text(text, value);
			return text;
		}

		void add_header_cell(Wt::WContainerWidget* row, const std::string& label)
		{
			auto* const cell = row->addNew<Wt::WContainerWidget>();
			cell->setHtmlTagName("th");
			// Without scope, a screen reader cannot tell a column header from a
			// row header, and axe flags the table.
			cell->setAttributeValue("scope", "col");
			auto* const text = cell->addNew<Wt::WText>();
			set_plain_text(text, label);
		}

		// ── The pages list ────────────────────────────────────────────────────

		class page_list_screen: public admin_shell
		{
		public:
			explicit page_list_screen(const render_context& ctx);

		private:
			void build();
			void create_page();
			void report(const std::string& message);

			// References, never the render_context itself: that struct is built
			// on the stack by the page controller and lives only for the
			// duration of the render, while these handlers fire long after it
			// has gone. The databases outlive the application session.
			content_db&           m_content;
			Wt::WText*            m_summary{nullptr};
			Wt::WContainerWidget* m_body{nullptr};
		};

		page_list_screen::page_list_screen(const render_context& ctx):
		  admin_shell{screen::pages, "Pages"}, m_content{ctx.content}
		{
			// Outside m_body on purpose: build() clears m_body, and a message
			// about what just happened must survive the rebuild that happened
			// because of it.
			m_summary = add_error_summary(body(), "page-list-summary");
			m_body    = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void page_list_screen::report(const std::string& message)
		{
			set_plain_text(m_summary, message);
			m_summary->show();
			m_summary->setFocus();
		}

		void page_list_screen::create_page()
		{
			const auto existing = m_content.load_pages(false);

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

			auto* const create = m_body->addNew<Wt::WPushButton>("New page");
			create->setId("new-page");
			create->setStyleClass("button button-primary");
			create->clicked().connect([this] { create_page(); });

			auto* const table = m_body->addNew<Wt::WContainerWidget>();
			table->setHtmlTagName("table");
			table->setStyleClass("admin-table");

			auto* const caption = table->addNew<Wt::WContainerWidget>();
			caption->setHtmlTagName("caption");
			auto* const caption_text = caption->addNew<Wt::WText>();
			set_plain_text(caption_text, "All pages");

			auto* const head = table->addNew<Wt::WContainerWidget>();
			head->setHtmlTagName("thead");
			auto* const head_row = head->addNew<Wt::WContainerWidget>();
			head_row->setHtmlTagName("tr");
			add_header_cell(head_row, "Slug");
			add_header_cell(head_row, "Title");
			add_header_cell(head_row, "Navigation order");
			add_header_cell(head_row, "State");

			auto* const rows = table->addNew<Wt::WContainerWidget>();
			rows->setHtmlTagName("tbody");

			for(const auto& page: m_content.load_pages(false))
			{
				auto* const row = rows->addNew<Wt::WContainerWidget>();
				row->setHtmlTagName("tr");

				auto* const slug_cell = row->addNew<Wt::WContainerWidget>();
				slug_cell->setHtmlTagName("td");

				auto* const link =
				  slug_cell->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, editor_path(page.slug)});
				// Format before text: a slug is derived from person-typed text.
				link->setTextFormat(Wt::TextFormat::Plain);
				link->setText(Wt::WString::fromUTF8(page.slug));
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
			void report(const std::string& message);
			void announce(const std::string& message);

			// See page_list_screen: references to the stores, never to the
			// render_context, which is a stack temporary.
			content_db&         m_content;
			revision_db&        m_revisions;
			auth::session_data& m_session;

			long long m_page_id{0};

			Wt::WText*            m_title_text{nullptr};
			Wt::WText*            m_summary{nullptr};
			Wt::WText*            m_live{nullptr};
			Wt::WContainerWidget* m_body{nullptr};

			form_field                m_slug;
			form_field                m_title;
			form_field                m_nav_label;
			form_field                m_meta_description;
			form_field                m_nav_order;
			form_field                m_published;
			std::vector<section_form> m_sections;
		};

		page_editor_screen::page_editor_screen(const page_entry& page, const render_context& ctx):
		  admin_shell{screen::pages, "Edit page"},
		  m_content{ctx.content},
		  m_revisions{ctx.revisions},
		  m_session{ctx.session},
		  m_page_id{page.id}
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
			m_summary = add_error_summary(body(), "page-editor-summary");
			m_live    = add_live_region(body());

			m_body = body()->addNew<Wt::WContainerWidget>();
			build();
		}

		void page_editor_screen::report(const std::string& message)
		{
			set_plain_text(m_summary, message);
			m_summary->show();
			m_summary->setFocus();
		}

		void page_editor_screen::announce(const std::string& message)
		{
			m_summary->hide();
			set_plain_text(m_live, message);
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
			m_published = add_form_field(form, "page-published", "Published", std::make_unique<Wt::WCheckBox>(), false);

			m_slug.control->setValueText(Wt::WString::fromUTF8(page.slug));
			m_title.control->setValueText(Wt::WString::fromUTF8(page.title));
			m_nav_label.control->setValueText(Wt::WString::fromUTF8(page.nav_label));
			m_meta_description.control->setValueText(Wt::WString::fromUTF8(page.meta_description));
			m_nav_order.control->setValueText(std::to_string(page.nav_order));
			dynamic_cast<Wt::WCheckBox*>(m_published.control)->setChecked(page.published);

			auto* const actions = parent->addNew<Wt::WContainerWidget>();
			actions->setStyleClass("admin-actions");

			auto* const save_button = actions->addNew<Wt::WPushButton>("Save");
			save_button->setId("save-page");
			save_button->setStyleClass("button button-primary");
			save_button->clicked().connect([this] { save(); });

			auto* const delete_button = actions->addNew<Wt::WPushButton>("Delete page");
			delete_button->setId("delete-page");
			delete_button->setStyleClass("button button-danger");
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
				                 (info != nullptr ? std::string{info->label} : "type not recognised"));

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
					picker->addItem("Keep unrecognised type (" + section.type + ")");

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

					auto* const help = block->addNew<Wt::WText>();
					help->setId(asset_id + "-help");
					help->setInline(false);
					help->setStyleClass("field-help");
					set_plain_text(help, std::string{type_info.asset_key_help});
					// add_form_field already pointed aria-describedby at the
					// error element; both ids have to be listed or naming the
					// help text silently unnames the error.
					fields.asset_key.control->setAttributeValue("aria-describedby",
					                                            asset_id + "-help " + asset_id + "-error");
				}

				auto* const remove = block->addNew<Wt::WPushButton>("Delete section");
				remove->setId(prefix + "-delete");
				remove->setStyleClass("button button-danger");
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
			auto* const add = add_block->addNew<Wt::WPushButton>("Add section");
			add->setId("add-section");
			add->setStyleClass("button button-secondary");
			add->clicked().connect([this] { add_section(); });
		}

		void page_editor_screen::save()
		{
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

			// Nothing in the schema enforces slug uniqueness, and find_page()
			// resolves a slug through Dbo's resultValue(), which THROWS on a
			// multi-row result rather than picking one. A duplicate does not
			// leave one page quietly unreachable — it takes BOTH of them down
			// with a 500, and the only way back is an edit to a database this
			// UI would also refuse to open.
			for(const auto& other: m_content.load_pages(false))
			{
				if(other.id != m_page_id && other.slug == slug)
				{
					set_field_error(m_slug, "Another page already uses that slug.");
					report("The page was not saved: another page already uses the slug '" + slug + "'.");
					return;
				}
			}

			if(title.empty())
			{
				set_field_error(m_title, "A page needs a title.");
				report("The page was not saved: it needs a title.");
				return;
			}

			// Snapshot the state BEFORE the write. A revision records what the
			// page used to be, so reverting to it restores that state;
			// snapshotting after would make every revision a copy of the thing
			// it is supposed to undo.
			const page_snapshot before{*current, m_content.load_sections(m_page_id)};

			page_entry updated       = *current;
			updated.slug             = slug;
			updated.title            = title;
			updated.nav_label        = trim(m_nav_label.control->valueText().toUTF8());
			updated.meta_description = m_meta_description.control->valueText().toUTF8();
			updated.nav_order        = parse_int(m_nav_order.control->valueText().toUTF8(), current->nav_order);
			updated.published        = dynamic_cast<Wt::WCheckBox*>(m_published.control)->isChecked();

			if(!m_content.update_page(updated))
			{
				report("This page no longer exists, so nothing was saved.");
				build();
				return;
			}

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
				  std::find_if(stored.begin(), stored.end(), [&](const section_entry& s) { return s.id == fields.id; });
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

			const auto          saved = m_content.find_page_by_id(m_page_id);
			const page_snapshot after{saved.value_or(updated), m_content.load_sections(m_page_id)};

			const auto summary = describe_page_change(before, after);
			m_revisions.record(entity_kind::page, m_page_id, to_json(before), m_session.user_id, summary);

			// The browser's URL still names the old slug after a rename, and a
			// refresh on it would 404. emitChange is false: this is the same
			// screen, already showing the saved state, so re-routing would
			// destroy and rebuild the widget tree from inside its own handler.
			if(auto* const app = Wt::WApplication::instance(); app != nullptr && before.page.slug != after.page.slug)
			{
				app->setInternalPath(editor_path(after.page.slug), false);
			}

			announce("Saved. " + summary);
			build();
		}

		void page_editor_screen::add_section()
		{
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
			// Scoped to this page's sections, for the same reason save() is:
			// delete_section matches on id alone, so an id from elsewhere would
			// delete another page's section.
			const auto stored = m_content.load_sections(m_page_id);
			const auto found =
			  std::find_if(stored.begin(), stored.end(), [&](const section_entry& s) { return s.id == section_id; });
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
		if(before.page.slug != after.page.slug)
		{
			changed.emplace_back("slug");
		}
		if(before.page.title != after.page.title)
		{
			changed.emplace_back("title");
		}
		if(before.page.nav_label != after.page.nav_label)
		{
			changed.emplace_back("nav label");
		}
		if(before.page.meta_description != after.page.meta_description)
		{
			changed.emplace_back("meta description");
		}
		if(before.page.nav_order != after.page.nav_order)
		{
			changed.emplace_back("nav order");
		}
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
