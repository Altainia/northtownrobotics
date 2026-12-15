#include "admin_shell.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <charconv>
#include <exception>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "admin/accounts_view.hpp"
#include "admin/attachment_review.hpp"
#include "admin/dashboard_view.hpp"
#include "admin/documents_admin.hpp"
#include "admin/draft_changes_view.hpp"
#include "admin/draft_preview.hpp"
#include "admin/event_editor.hpp"
#include "admin/history_view.hpp"
#include "admin/inbox_view.hpp"
#include "admin/media_library_view.hpp"
#include "admin/page_editor.hpp"
#include "admin/photo_tray_view.hpp"
#include "admin/people_editor.hpp"
#include "admin/robot_editor.hpp"
#include "admin/sponsor_editor.hpp"
#include "admin/terminals_view.hpp"
#include "admin/worklist_pages.hpp"
#include "auth/role.hpp"
#include "text.hpp"
#include "widgets/page_link.hpp"
#include "widgets/scroll_region.hpp"
#include "widgets/ui_text.hpp"

namespace admin
{
	namespace
	{
		// The row id out of an editor path's remainder, or nullopt.
		//
		// from_chars rather than stoi: the remainder is whatever a visitor put
		// in the URL bar, and stoi throws on "" and on "abc" — inside a page
		// controller that becomes a 500 where a 404 was the answer. Trailing
		// junk is rejected too ("12x" is not id 12), and so is a further
		// separator: /admin/robots/12/edit names no screen, and resolving it to
		// the robot editor would have two URLs render the same screen with only
		// one of them linked from anywhere.
		std::optional<long long> parse_id(std::string_view text)
		{
			// Tested BEFORE from_chars, not alongside it. An empty string_view's
			// data() may be null, and handing a null pair to from_chars is
			// undefined behaviour however unfailingly it happens to return
			// invalid_argument today.
			if(text.empty())
			{
				return std::nullopt;
			}

			long long  value  = 0;
			const auto begin  = text.data();
			const auto end    = begin + text.size();
			const auto result = std::from_chars(begin, end, value);
			if(result.ec != std::errc{} || result.ptr != end)
			{
				return std::nullopt;
			}
			return value;
		}

		// A tab's visible label: its own span, carrying the same string as
		// data-label. _admin.scss reserves the bold width of the label with a
		// hidden ::after copying it, so a tab bolding on hover cannot push its
		// neighbours along. On the label rather than the link, so the Inbox
		// tab's count badge can sit beside it in the same row. The two must
		// never disagree, so they are only ever set together.
		void add_tab_label(Wt::WAnchor* link, const std::string& label)
		{
			auto* const text = ui::add_text(link, label, "admin-tab-label");
			text->setAttributeValue("data-label", Wt::WString::fromUTF8(label));
		}
	} // namespace

	admin_shell::admin_shell(screen active, const std::string& title, admin_access access)
	{
		setStyleClass("admin");

		// The frame emits the page's only <h1>, so no individual screen can
		// forget it or add a second one. Constructed with TextFormat::Plain
		// rather than set afterwards: WText sanitises inside setText()
		// against whatever format is current at that instant, so the reverse
		// order escapes nothing (see widgets/form_field.hpp).
		auto* const heading = addNew<Wt::WText>(Wt::WString::fromUTF8(title), Wt::TextFormat::Plain);
		heading->setHtmlTagName("h1");
		heading->setStyleClass("admin-title");
		m_heading = heading;

		auto* const navigation = addNew<Wt::WContainerWidget>();
		navigation->setHtmlTagName("nav");
		navigation->setStyleClass("admin-nav");
		// Named, because the site nav is a second <nav> in the same document
		// and a screen reader listing landmarks must be able to tell them
		// apart. site_shell's is labelled "Main".
		navigation->setAttributeValue("aria-label", "Admin sections");

		// Two rows, each one line that scrolls sideways inside its own named
		// region on a phone (ui::add_scroll_region), never the page: the top
		// row, Overview, Content, Accounts, Terminals, History and Inbox, and
		// inside any content screen a second row of the eight content tabs.
		// A drop-down "Content" menu was rejected: it hides which screen is
		// current and needs a <details> no Ajax update can build.
		//
		// The top row has no visible heading to be named by, so its name is
		// hidden text beside it, outside the scrolling box.
		auto* const top_name = ui::add_text(navigation, "Site admin", "visually-hidden");
		top_name->setId("admin-nav-top-name");
		auto* const top_region = ui::add_scroll_region(navigation, "admin-nav-top-name", "admin-nav-row");
		top_region->setId("admin-nav-top");
		auto* const top = top_region->addNew<Wt::WContainerWidget>();
		top->setHtmlTagName("ul");

		const bool            in_content   = group_of(active) == tab_group::content;
		Wt::WContainerWidget* content_list = nullptr;
		// Content is shown only to a viewer who may open a screen under it,
		// and leads to the first of them: Pages, or Photos for someone who
		// may only upload photos. Set here, once.
		const auto content_link = content_landing(access);
		bool       content_tab  = false;

		// One tab: an <li> holding a page link, never an InternalPath one: a
		// tab is something a person opens in a new tab, and an InternalPath
		// link carries this tab's ?wtd= in a session without cookies
		// (widgets/page_link.hpp). A plain click changes the screen in this
		// session, in place, keeping the page's scroll and focus on this tab
		// (its id is stable, so the rebuilt bar's copy is the one focused); a
		// modified click and a visitor without JavaScript follow the href
		// (ui::in_session).
		const auto add_tab = [](Wt::WContainerWidget* list, std::string_view path, std::string_view label) {
			auto* const li = list->addNew<Wt::WContainerWidget>();
			li->setHtmlTagName("li");
			auto* const link = li->addNew<Wt::WAnchor>(ui::page_link(std::string{path}));
			link->setId("admin-tab-" + text::to_lower(label));
			ui::in_session(link, std::string{path});
			add_tab_label(link, std::string{label});
			return std::pair{li, link};
		};

		for(std::size_t i = 0; i < admin_screens.size(); ++i)
		{
			const auto& info = admin_screens[i];
			// Part B builds the media and inbox screens. Offering a coach a
			// link that 404s is worse than not offering it at all, so the
			// table declares them — routing and Part B agree on their paths
			// from the start — and this is what keeps them out of the UI
			// until they exist.
			if(!info.implemented)
			{
				continue;
			}

			auto* list = top;
			if(info.group == tab_group::content)
			{
				if(!content_tab && content_link.has_value())
				{
					// The Content tab takes the group's place in the top
					// row, leading to this viewer's first content screen.
					content_tab      = true;
					auto* const link = add_tab(top, *content_link, "Content").second;
					if(in_content)
					{
						// The current section rather than the current page:
						// the page is the second row's tab. "true", the
						// value for the current item of a set.
						link->setAttributeValue("aria-current", "true");
						link->addStyleClass("is-active");
					}
				}
				if(!in_content)
				{
					continue;
				}
				if(content_list == nullptr)
				{
					// Named by the Content tab's own visible word.
					auto* const region =
					  ui::add_scroll_region(navigation, "admin-tab-content", "admin-nav-row admin-nav-content");
					region->setId("admin-nav-content");
					content_list = region->addNew<Wt::WContainerWidget>();
					content_list->setHtmlTagName("ul");
				}
				list = content_list;
			}

			const auto [li, link] = add_tab(list, info.path, info.label);
			m_tabs[i]             = li;

			if(info.id == screen::inbox)
			{
				// Answering people, not maintaining the site: the one tab
				// set apart at the far end of the top row. Same list, so the
				// keyboard order and what a screen reader lists are
				// unchanged — the separation is visual only.
				li->setStyleClass("admin-nav-inbox");
				m_inbox_link = link;
			}

			if(info.id == active)
			{
				// The non-visual signal of which screen is current. The
				// style class beside it is decoration only: colour alone
				// must never be what carries the meaning.
				//
				// Unlike site_shell, inactive links get no aria-current at
				// all rather than aria-current="false". This shell is built
				// once with the active screen already known, so there is no
				// earlier value to overwrite — and Wt writes an attribute
				// verbatim rather than removing it, which is the whole
				// reason site_shell needs the "false".
				link->setAttributeValue("aria-current", "page");
				link->addStyleClass("is-active");
			}
		}

		m_body = addNew<Wt::WContainerWidget>();
		m_body->setStyleClass("admin-body");
	}

	// Every /admin path to its screen. File-local: render_admin_screen below
	// is the one entry point, and it adds what every screen shares.
	static std::unique_ptr<Wt::WWidget> dispatch_admin_screen(const std::string& path, const render_context& ctx)
	{
		// The editor paths are matched first, because find_screen() matches
		// exactly: /admin/pages/frc claims no screen of its own, and the list
		// screen it belongs to would otherwise never see it.
		if(path.starts_with("/admin/pages/"))
		{
			// The remainder is a slug, not a path: a slug containing '/' cannot
			// exist (slugify strips it), so anything with a further separator is
			// a probe and resolves to nullptr — which routing turns into a 404.
			const std::string rest = path.substr(std::string_view{"/admin/pages/"}.size());
			// <slug>/album/<section>/<n>: a gallery photo's own page, before
			// the slug's own parse (a slug holds no '/').
			if(const auto album = rest.find("/album/"); album != std::string::npos)
			{
				const auto slug  = rest.substr(0, album);
				const auto photo = parse_album_photo(std::string_view{rest}.substr(album + 7), true);
				if(slug.empty() || slug.find('/') != std::string::npos || !photo.has_value())
				{
					return nullptr;
				}
				return make_page_editor(slug, ctx, *photo);
			}
			// <slug>/open/<section>: the editor with that section drawn open
			// (the way back from a gallery photo's own page).
			if(const auto open = rest.find("/open/"); open != std::string::npos)
			{
				const auto slug    = rest.substr(0, open);
				const auto section = rest.substr(open + 6);
				if(slug.empty() || slug.find('/') != std::string::npos || !is_section_ref(section))
				{
					return nullptr;
				}
				return make_page_editor(slug, ctx, std::nullopt, section);
			}
			// <slug>/changes[/draft | /submission/<n>]: what the draft
			// changes (draft_changes_view.hpp); anything else under /changes
			// falls through to the 404 below.
			if(const auto slash = rest.find('/'); slash != std::string::npos)
			{
				if(const auto which = parse_changes_tail(std::string_view{rest}.substr(slash)); which.has_value())
				{
					const auto slug = rest.substr(0, slash);
					return slug.empty() ? nullptr : make_page_changes(slug, ctx, *which);
				}
			}
			// <slug>/preview/draft: the shared draft, always (the 404 with
			// none).
			constexpr std::string_view draft = "/preview/draft";
			if(rest.ends_with(draft))
			{
				const std::string slug = rest.substr(0, rest.size() - draft.size());
				if(slug.empty() || slug.find('/') != std::string::npos)
				{
					return nullptr;
				}
				return make_page_draft_preview(slug, ctx);
			}
			// <slug>/preview, and nothing else after a slug: the viewer's
			// own working copy, else the draft, else the live page, drawn by
			// the public renderers.
			constexpr std::string_view preview = "/preview";
			if(rest.ends_with(preview))
			{
				const std::string slug = rest.substr(0, rest.size() - preview.size());
				if(slug.empty() || slug.find('/') != std::string::npos)
				{
					return nullptr;
				}
				return make_page_preview(slug, ctx);
			}
			const std::string& slug = rest;
			if(slug.empty() || slug.find('/') != std::string::npos)
			{
				return nullptr;
			}
			return make_page_editor(slug, ctx);
		}

		// The three entity editors are keyed on the row id rather than on a
		// slug. Sponsors and events have no slug at all, and a robot's slug is
		// the one field its editor exists to repair — a slug-keyed path cannot
		// open the row whose slug is the problem.
		// <id>/preview, and nothing else after an id: the viewer's own
		// working copy, else the draft, else the live item, drawn by the
		// public renderer — a robot's page, the sponsors section with the
		// sponsor in its tier, the schedule with the event in place.
		// <id>/preview/draft: the shared draft, always (the 404 with none).
		using item_screen = std::unique_ptr<Wt::WWidget> (*)(long long, const render_context&);
		struct item_routes
		{
			std::string_view prefix;
			entity_kind      kind;
			item_screen      editor;
			item_screen      preview;
			item_screen      draft_preview;
		};
		static constexpr item_routes items[] = {
		  {"/admin/robots/", entity_kind::robot, make_robot_editor, make_robot_preview, make_robot_draft_preview},
		  {"/admin/sponsors/", entity_kind::sponsor, make_sponsor_editor, make_sponsor_preview,
		   make_sponsor_draft_preview},
		  {"/admin/events/", entity_kind::event, make_event_editor, make_event_preview, make_event_draft_preview},
		};
		for(const auto& item: items)
		{
			if(!path.starts_with(item.prefix))
			{
				continue;
			}
			const auto rest = std::string_view{path}.substr(item.prefix.size());
			// <id>/album/<n>: a robot's gallery photo's own page.
			if(item.prefix == "/admin/robots/")
			{
				if(const auto album = rest.find("/album/"); album != std::string_view::npos)
				{
					const auto id    = parse_id(rest.substr(0, album));
					const auto photo = parse_album_photo(rest.substr(album + 7), false);
					return id.has_value() && photo.has_value() ? make_robot_editor(*id, ctx, *photo) : nullptr;
				}
			}
			// <id>/changes[/draft | /submission/<n>]: what the draft changes.
			if(const auto slash = rest.find('/'); slash != std::string_view::npos)
			{
				if(const auto which = parse_changes_tail(rest.substr(slash)); which.has_value())
				{
					const auto id = parse_id(rest.substr(0, slash));
					return id.has_value() ? make_item_changes(item.kind, *id, ctx, *which) : nullptr;
				}
			}
			constexpr std::string_view draft = "/preview/draft";
			if(rest.ends_with(draft))
			{
				const auto id = parse_id(rest.substr(0, rest.size() - draft.size()));
				return id.has_value() ? item.draft_preview(*id, ctx) : nullptr;
			}
			constexpr std::string_view preview = "/preview";
			if(rest.ends_with(preview))
			{
				const auto id = parse_id(rest.substr(0, rest.size() - preview.size()));
				return id.has_value() ? item.preview(*id, ctx) : nullptr;
			}
			const auto id = parse_id(rest);
			return id.has_value() ? item.editor(*id, ctx) : nullptr;
		}

		// Before the id parse: "all" is not a number, so it can never be a
		// submission's id, and matching it exactly keeps /admin/inbox/all/x a
		// 404. Wt's internal paths carry no query string, which is why the
		// full list is a path of its own rather than ?all.
		if(path == "/admin/inbox/all")
		{
			return make_inbox_list(ctx, true);
		}

		if(path.starts_with("/admin/inbox/"))
		{
			const auto id = parse_id(std::string_view{path}.substr(std::string_view{"/admin/inbox/"}.size()));
			return id.has_value() ? make_inbox_detail(*id, ctx) : nullptr;
		}

		// Before find_screen, which matches exactly: /admin/media/people
		// claims no screen of its own and the media screen it sits under
		// would otherwise never see it. Exact rather than a prefix, so
		// /admin/media/people/anything resolves to nothing and becomes a
		// 404.
		// Each worklist the overview counts, on a page of its own. Exact
		// match, so /admin/worklists/missing/x resolves to nothing.
		if(const auto* const list = find_worklist(path); list != nullptr)
		{
			// The route gate already asked may_open; asked again here, so no
			// caller can hand a drafter an image list or the Needs input page.
			if(is_limited(access_of(ctx.session)) && list->id != worklist::drafts)
			{
				return nullptr;
			}
			return make_worklist_page(list->id, ctx);
		}

		// Same reasoning, one screen along: /admin/media/tasks is the review
		// screen for every file attached to a task. Before find_screen for
		// the reason above, and exact rather than a prefix so
		// /admin/media/tasks/anything resolves to nothing and becomes a 404.
		if(path == "/admin/media/tasks")
		{
			return make_attachment_review(ctx);
		}

		// Adding a coach or an alumnus without JavaScript: the two pages
		// under /admin/media/people, exact, so anything else under it stays
		// a 404.
		if(path == "/admin/media/people/staff/new")
		{
			return make_people_editor(ctx, people_view::add_staff);
		}
		if(path == "/admin/media/people/alumni/new")
		{
			return make_people_editor(ctx, people_view::add_alumni);
		}
		// A person's own page, by a canonical index (no sign, no leading
		// zero); make_people_editor answers null for one that names nobody.
		if(const auto person = people_person_path(path); person.has_value())
		{
			return make_people_editor(ctx, person->view, person->index);
		}

		// The library and everything under it but People and the task
		// attachments (matched above and below): its chips, sort, paging and
		// search, /admin/media/new and /admin/media/image/<key>.
		// media_library_view.cpp decides what each path means, and nullptr
		// (the 404) for the rest.
		if(path == path_for(screen::media) ||
		   (path.starts_with(std::string{path_for(screen::media)} + "/") && path != path_for(screen::people)))
		{
			return make_media_library(path, ctx);
		}

		// /admin/documents and its no-JavaScript pages: documents_admin.cpp
		// decides what each path under it means, and nullptr for the rest.
		if(path.starts_with("/admin/documents/"))
		{
			return make_documents_screen(path, ctx);
		}

		const auto* const info = find_screen(path);
		if(info == nullptr || !info->implemented)
		{
			return nullptr;
		}

		switch(info->id)
		{
		case screen::dashboard:
		{
			// A drafter's overview holds only the drafts tile: the image
			// worklists and the glance read the media and contact stores a
			// drafter does not manage (dashboard_view.cpp).
			return make_dashboard(ctx);
		}
		case screen::pages:
		{
			return make_page_list(ctx);
		}
		case screen::robots:
		{
			return make_robot_list(ctx);
		}
		case screen::sponsors:
		{
			return make_sponsor_list(ctx);
		}
		case screen::events:
		{
			return make_event_list(ctx);
		}
		case screen::history:
		{
			return make_history_view(ctx);
		}
		case screen::photos:
		{
			return make_photo_tray_view(ctx);
		}
		case screen::media:
		{
			return make_media_library(path, ctx);
		}
		case screen::inbox:
		{
			return make_inbox_list(ctx);
		}
		case screen::people:
		{
			// /admin/media/people: its own tab, under Media in the URL.
			// Exact, as every find_screen match is, so
			// /admin/media/people/anything resolves to nothing but its two
			// Add pages, matched above.
			return make_people_editor(ctx);
		}
		case screen::documents:
		{
			return make_documents_screen(path, ctx);
		}
		default:
			// Every screen enum value is handled above; this is a
			// defensive fallback rather than a reachable case. Resolves
			// to nothing, which routing turns into the site's 404 — the
			// same answer a typo gets, rather than an empty frame that
			// looks like a working screen.
			return nullptr;
		}
	}

	Wt::WContainerWidget* admin_shell::heading_actions()
	{
		if(m_heading_actions == nullptr)
		{
			// The <h1> moves into a row with the actions after it, so the two
			// sit opposite each other and wrap under each other on a phone.
			// Still the first thing in the frame, still the only <h1>.
			auto row = std::make_unique<Wt::WContainerWidget>();
			row->setStyleClass("admin-heading");
			row->addWidget(removeWidget(m_heading));
			m_heading_actions = row->addNew<Wt::WContainerWidget>();
			m_heading_actions->setStyleClass("admin-heading-actions");
			insertWidget(0, std::move(row));
		}
		return m_heading_actions;
	}

	void admin_shell::set_inbox_unhandled(std::size_t unhandled)
	{
		if(m_inbox_link == nullptr)
		{
			return;
		}
		// Redrawn whole: the label, then with a count the badge and the
		// words only a screen reader hears. "Inbox 2 unhandled" says what the
		// number counts; a bare "Inbox 2" would not.
		m_inbox_link->clear();
		add_tab_label(m_inbox_link, "Inbox");
		if(unhandled > 0)
		{
			ui::add_text(m_inbox_link, " ", "visually-hidden");
			ui::add_text(m_inbox_link, std::to_string(unhandled), "admin-nav-count");
			ui::add_text(m_inbox_link, " unhandled", "visually-hidden");
		}
	}

	void admin_shell::set_viewer(const auth::session_data& viewer)
	{
		const auto access = access_of(viewer);
		for(std::size_t i = 0; i < admin_screens.size(); ++i)
		{
			const auto id      = admin_screens[i].id;
			const bool allowed = access != admin_access::full ? may_open(access, admin_screens[i].path)
			                     : id == screen::terminals    ? viewer.user_role == auth::role::admin
			                     : id == screen::accounts
			                       ? auth::can(viewer.capabilities, auth::capability::manage_users)
			                       : true;
			if(!allowed && m_tabs[i] != nullptr)
			{
				if(id == screen::inbox)
				{
					// The anchor goes with its <li>; set_inbox_unhandled
					// must not reach it afterwards.
					m_inbox_link = nullptr;
				}
				std::exchange(m_tabs[i], nullptr)->removeFromParent();
			}
		}
	}

	// Every screen in the admin frame gets the Inbox tab's count from here.
	static std::unique_ptr<Wt::WWidget> finish_frame(std::unique_ptr<Wt::WWidget> screen, const render_context& ctx);

	std::unique_ptr<Wt::WWidget> render_admin_screen(const std::string& path, const render_context& ctx)
	{
		return finish_frame(dispatch_admin_screen(path, ctx), ctx);
	}

	std::unique_ptr<Wt::WWidget> render_terminals_screen(const render_context& ctx)
	{
		return finish_frame(make_terminals_view(ctx), ctx);
	}

	std::unique_ptr<Wt::WWidget> render_accounts_screen(const std::string& path, const render_context& ctx)
	{
		return finish_frame(make_accounts_screen(path, ctx), ctx);
	}

	static std::unique_ptr<Wt::WWidget> finish_frame(std::unique_ptr<Wt::WWidget> screen, const render_context& ctx)
	{
		// Every admin screen is an admin_shell; the cast is the honest way to
		// say so without making every make_* factory return the concrete type.
		if(auto* const shell = dynamic_cast<admin_shell*>(screen.get()); shell != nullptr)
		{
			shell->set_viewer(ctx.session);

			// A count that cannot be read leaves the plain "Inbox" rather
			// than throwing: the dashboard's own read guard exists so that a
			// broken database still renders /admin, where a coach goes to
			// find out what is wrong, and a 500 from the tab label would
			// undo it. The inbox itself, opened, says what it can.
			// Only for a viewer who has the Inbox tab: a drafter or uploader
			// may not read the contact domain at all.
			if(access_of(ctx.session) != admin_access::full)
			{
				return screen;
			}
			try
			{
				shell->set_inbox_unhandled(ctx.contact_store.unhandled_count());
			}
			catch(const std::exception& e)
			{
				// One line, so a tab that quietly lost its count is not a
				// mystery on the server's terminal.
				std::cerr << "admin: the unhandled contact count could not be read: " << e.what() << "\n";
				shell->set_inbox_unhandled(0);
			}
		}
		return screen;
	}
} // namespace admin
