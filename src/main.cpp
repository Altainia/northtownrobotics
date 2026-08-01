#include <Wt/WApplication.h>
#include <Wt/WServer.h>

#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "content/seed_loader.hpp"
#include "media/media_resource.hpp"
#include "media/media_scanner.hpp"
#include "northtown_app.hpp"
#include "pages/permanent_redirect.hpp"
#include "pages/robot_page.hpp"
#include "paths.hpp"

namespace
{
	// Media lives outside the repository and outside the docroot, so its
	// location is a runtime option rather than a build-time path.
	std::filesystem::path media_dir_from_args(int argc, char** argv, const std::filesystem::path& fallback)
	{
		for(int i = 1; i + 1 < argc; ++i)
		{
			if(std::string{argv[i]} == "--media-dir")
			{
				return std::filesystem::path{argv[i + 1]};
			}
		}
		return fallback;
	}
} // namespace

int main(int argc, char** argv)
{
	try
	{
		Wt::WServer server{argc, argv};

		const auto app_root    = std::filesystem::path{server.appRoot()};
		const auto db_path     = (app_root / "northtown.db").string();
		const auto content_dir = app_root / "content";
		const auto media_dir   = media_dir_from_args(argc, argv, app_root / "media");

		// Front-load seeding and scanning so a broken fixture aborts boot
		// loudly rather than surfacing on a user's first request.
		{
			content_db db{db_path};
			// seed_from_directory silently no-ops on a non-empty database (see its
			// own comment on why: staging semantics need that guard so a bad
			// fixture's partial write is never made permanent). Silent is right
			// for the code path; silent at this log is not — without it, an
			// operator edits a fixture, restarts, sees nothing change, and the
			// obvious next move is deleting the database, taking every contact
			// submission with it.
			if(db.page_count() > 0)
			{
				std::cout << "content: database already seeded; fixtures not re-read (delete " << db_path
				          << " to re-seed)\n";
			}
			const auto seeded = content::seed_from_directory(db, content_dir);
			for(const auto& error: seeded.errors)
			{
				std::cerr << error << "\n";
			}
			if(seeded.pages > 0)
			{
				std::cout << "seeded " << seeded.pages << " pages, " << seeded.sections << " sections, "
				          << seeded.robots << " robots, " << seeded.sponsors << " sponsors, " << seeded.events
				          << " events\n";
			}

			media_db   media{db_path};
			const auto scanned = media::scan(media, media_dir);
			for(const auto& error: scanned.errors)
			{
				std::cerr << error << "\n";
			}
			if(scanned.reconciliation_skipped)
			{
				// The line that tells someone their takedown did not happen: the
				// errors above are easy to mistake for noise about one broken
				// image, but the real consequence is that nothing was removed —
				// for anyone — this boot.
				std::cerr << "media: reconciliation SKIPPED because of the " << scanned.errors.size()
				          << " error(s) above — entries removed from the manifest have NOT been removed "
				             "from the site. Fix the errors and restart.\n";
			}
			// Reconciliation only ran when the scan was clean (see the guard in
			// media::scan), so a nonzero count here means a takedown just took
			// effect — the operator removed an entry and this is where they see
			// that it worked.
			if(scanned.assets_removed > 0 || scanned.media_items_removed > 0 || scanned.alumni_removed > 0 ||
			   scanned.staff_removed > 0)
			{
				std::cout << "media: removed " << scanned.assets_removed << " assets, " << scanned.media_items_removed
				          << " media items, " << scanned.alumni_removed << " alumni, " << scanned.staff_removed
				          << " staff no longer present in the manifest\n";
			}

			// Assets are absent at build time by design, so this is where a
			// fixture pointing at a missing image gets reported.
			for(const auto& key: media::find_unresolved(media, db.referenced_asset_keys()))
			{
				std::cerr << "media: unresolved asset key referenced by content: " << key << "\n";
			}
		}

		auto media_serving = std::make_shared<media_resource>(media_dir);
		server.addResource(media_serving, std::string{paths::media_prefix});

		// Retired GoDaddy URLs are indexed. Serving the new content under the old
		// path would be duplicate content; these emit a real 301 instead, before
		// any session exists.
		std::vector<std::shared_ptr<permanent_redirect>> legacy_mounts;
		for(const auto& [legacy, modern]: robots::legacy_redirects())
		{
			auto resource = std::make_shared<permanent_redirect>(std::string{paths::robot_prefix} + modern);
			server.addResource(resource, "/" + legacy);
			legacy_mounts.push_back(std::move(resource));
		}

		server.addEntryPoint(Wt::EntryPointType::Application,
		                     [db_path](const Wt::WEnvironment& env) { return std::make_unique<northtown_app>(env, db_path); });

		server.run();
	}
	catch(const std::exception& e)
	{
		std::cerr << "fatal: " << e.what() << "\n";
		return 1;
	}
	return 0;
}
