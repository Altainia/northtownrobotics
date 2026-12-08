#include "documents_view.hpp"

#include <Wt/WAnchor.h>

#include <map>
#include <string>
#include <vector>

#include "auth/capability.hpp"
#include "media/file_types.hpp"
#include "paths.hpp"
#include "text.hpp"
#include "widgets/page_link.hpp"
#include "widgets/render_context.hpp"
#include "widgets/ui_text.hpp"

namespace documents
{
	namespace
	{
		// "PDF, 820.0 KB": the type a member will open, and how large it is,
		// through the size rule every other file list on the site uses.
		std::string meta_line(const document_entry& d)
		{
			return std::string{media::type_label(d.kind)} + ", " +
			       text::human_size(static_cast<std::uintmax_t>(d.size_bytes < 0 ? 0 : d.size_bytes));
		}

		void add_document(Wt::WContainerWidget* list, const document_entry& d, const auth::session_data& session)
		{
			const auto id   = std::to_string(d.id);
			auto* const item = list->addNew<Wt::WContainerWidget>();
			item->setHtmlTagName("li");
			item->setStyleClass("document-item");

			// A download: the resource's own Content-Disposition makes the
			// browser save it, so the link stays in this tab, unmarked.
			auto* const link = item->addNew<Wt::WAnchor>(ui::page_link(std::string{paths::document_prefix} + id));
			link->setId("document-link-" + id);
			link->setStyleClass("document-title");
			ui::set_plain_text(link, d.title);

			if(!text::is_blank(d.description))
			{
				ui::add_paragraph(item, d.description, "document-description")->setId("document-description-" + id);
			}
			ui::add_paragraph(item, meta_line(d), "document-meta")->setId("document-meta-" + id);

			// Only an administer_site holder sees a document outside their
			// role's set: say who else does, so a coach sees what members see.
			if(auth::can(session.capabilities, auth::capability::administer_site) &&
			   (d.roles & role_bit(session.user_role)) == 0)
			{
				ui::add_paragraph(item, visible_to_line(d.roles), "document-visible-to")->setId("document-visible-" + id);
			}
		}
	} // namespace

	documents_view::documents_view(const render_context& ctx, document_db& db)
	{
		setStyleClass("documents-page");
		ui::add_heading(this, "h1", "Documents")->setId("documents-heading");

		const auto& session = ctx.session;
		// Grouped by heading, in documents()'s order (heading position, then
		// position), keeping only what this viewer may open.
		std::map<long long, std::vector<document_entry>> visible;
		for(auto& d: db.documents())
		{
			if(may_open(session, d.roles))
			{
				visible[d.heading_id].push_back(std::move(d));
			}
		}

		bool any = false;
		for(const auto& heading: db.headings())
		{
			const auto found = visible.find(heading.id);
			if(found == visible.end())
			{
				continue;
			}
			any = true;
			const auto id    = std::to_string(heading.id);
			auto* const group = addNew<Wt::WContainerWidget>();
			group->setStyleClass("documents-group");
			ui::add_heading(group, "h2", heading.title)->setId("documents-group-" + id);
			auto* const list = group->addNew<Wt::WContainerWidget>();
			list->setHtmlTagName("ul");
			list->setStyleClass("documents-list");
			list->setId("documents-list-" + id);
			for(const auto& d: found->second)
			{
				add_document(list, d, session);
			}
		}

		if(!any)
		{
			ui::add_paragraph(this, "There are no documents for you yet.")->setId("documents-empty");
		}
	}
} // namespace documents
