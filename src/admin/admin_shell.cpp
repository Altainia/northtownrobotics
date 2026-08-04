#include "admin_shell.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include <string_view>

#include "admin/history_view.hpp"
#include "admin/page_editor.hpp"

namespace admin
{
	admin_shell::admin_shell(screen active, const std::string& title)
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

		auto* const navigation = addNew<Wt::WContainerWidget>();
		navigation->setHtmlTagName("nav");
		navigation->setStyleClass("admin-nav");
		// Named, because the site nav is a second <nav> in the same document
		// and a screen reader listing landmarks must be able to tell them
		// apart. site_shell's is labelled "Main".
		navigation->setAttributeValue("aria-label", "Admin sections");

		auto* const list = navigation->addNew<Wt::WContainerWidget>();
		list->setHtmlTagName("ul");

		for(const auto& info: admin_screens)
		{
			// Part B builds the media and inbox screens. Offering a coach a
			// link that 404s is worse than not offering it at all, so the
			// table declares them — routing and Part B agree on their paths
			// from the start — and this is what keeps them out of the UI
			// until they exist.
			if(!info.implemented)
			{
				continue;
			}

			auto* const li = list->addNew<Wt::WContainerWidget>();
			li->setHtmlTagName("li");

			auto* const link = li->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, std::string{info.path}});
			// Format before text, for the reason above. The labels are
			// compile-time constants today, but the ordering is the habit
			// that has to hold everywhere or it holds nowhere.
			link->setTextFormat(Wt::TextFormat::Plain);
			link->setText(Wt::WString::fromUTF8(std::string{info.label}));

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

	std::unique_ptr<Wt::WWidget> render_admin_screen(const std::string& path, const render_context& ctx)
	{
		// The editor paths are matched first, because find_screen() matches
		// exactly: /admin/pages/frc claims no screen of its own, and the list
		// screen it belongs to would otherwise never see it.
		if(path.starts_with("/admin/pages/"))
		{
			// The remainder is a slug, not a path: a slug containing '/' cannot
			// exist (slugify strips it), so anything with a further separator is
			// a probe and resolves to nullptr — which routing turns into a 404.
			const std::string slug = path.substr(std::string_view{"/admin/pages/"}.size());
			if(slug.empty() || slug.find('/') != std::string::npos)
			{
				return nullptr;
			}
			return make_page_editor(slug, ctx);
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
				// Titled for the surface rather than for its nav label
				// ("Overview" reads as a section heading, not as the name
				// of the page you have just arrived at), and matching the
				// browser title northtown_app sets alongside it.
				auto        shell = std::make_unique<admin_shell>(screen::dashboard, "Site administration");
				auto* const intro = shell->body()->addNew<Wt::WText>(Wt::WString::fromUTF8("Choose a section to edit."),
				                                                     Wt::TextFormat::Plain);
				intro->setHtmlTagName("p");
				return shell;
			}
			case screen::pages:
			{
				return make_page_list(ctx);
			}
			case screen::history:
			{
				return make_history_view(ctx);
			}
			default:
				// Tasks 12-13 add the remaining screens here. Until then a
				// declared-but-unbuilt screen resolves to nothing, which
				// routing turns into the site's 404 — the same answer a
				// typo gets, rather than an empty frame that looks like a
				// working screen.
				return nullptr;
		}
	}
} // namespace admin
