#include <Wt/WApplication.h>
#include <Wt/WServer.h>

#include <algorithm>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "admin/content_export.hpp"
#include "admin/draft_db.hpp"
#include "admin/revision_db.hpp"
#include "attendance/attendance_db.hpp"
#include "contact/contact_db.hpp"
#include "mail/mail_queue.hpp"
#include "media/tray_db.hpp"
#include "media/image_shrink.hpp"
#include "attendance/team_clock.hpp"
#include "attendance/terminal_resource.hpp"
#include "auth/google_sign_in.hpp"
#include "auth/user_db.hpp"
#include "contact/contact_guard.hpp"
#include "content/seed_loader.hpp"
#include "documents/document_db.hpp"
#include "documents/document_resource.hpp"
#include "mail/config.hpp"
#include "mail/mail_service.hpp"
#include "media/manifest_writer.hpp"
#include "media/media_store.hpp"
#include "media/media_resource.hpp"
#include "media/unlisted_resource.hpp"
#include "media/media_scanner.hpp"
#include "northtown_app.hpp"
#include "pages/permanent_redirect.hpp"
#include "pages/robot_page.hpp"
#include "paths.hpp"
#include "site_url.hpp"
#include "tasks/attachment_resource.hpp"
#include "tasks/digest_source.hpp"
#include "tasks/task_db.hpp"
#include "theme_resource.hpp"
#include "widgets/live_period.hpp"

namespace
{
	// A flag that takes exactly one value can show up in three states, not
	// two: absent (never typed), ok (typed with a usable value), or malformed
	// (typed as the last token with nothing after it, or followed by a token
	// that starts with '-' and is therefore almost certainly the *next*
	// flag rather than this one's value). Collapsing malformed into absent is
	// what let `--create-admin` as the last argument silently fall through to
	// starting a live server, and collapsing it into ok is what let
	// `--approot` be swallowed as a username by `--create-admin --approot
	// /tmp/dir`. Every caller below must treat malformed as a hard failure.
	enum class arg_state
	{
		absent,
		ok,
		malformed,
	};

	bool looks_like_a_flag(const std::string& token)
	{
		return token.starts_with('-');
	}

	// Media lives outside the repository and outside the docroot, so its
	// location is a runtime option rather than a build-time path.
	struct media_dir_arg
	{
		arg_state             state{arg_state::absent};
		std::filesystem::path path;
	};

	media_dir_arg media_dir_from_args(int argc, char** argv)
	{
		for(int i = 1; i < argc; ++i)
		{
			if(std::string{argv[i]} != "--media-dir")
			{
				continue;
			}
			if(i + 1 >= argc || looks_like_a_flag(std::string{argv[i + 1]}))
			{
				return {arg_state::malformed, {}};
			}
			return {arg_state::ok, std::filesystem::path{argv[i + 1]}};
		}
		return {arg_state::absent, {}};
	}

	// One-shot provisioning mode.
	struct create_admin_arg
	{
		arg_state   state{arg_state::absent};
		std::string username;
	};

	create_admin_arg create_admin_from_args(int argc, char** argv)
	{
		for(int i = 1; i < argc; ++i)
		{
			if(std::string{argv[i]} != "--create-admin")
			{
				continue;
			}
			if(i + 1 >= argc || looks_like_a_flag(std::string{argv[i + 1]}))
			{
				return {arg_state::malformed, {}};
			}
			return {arg_state::ok, std::string{argv[i + 1]}};
		}
		return {arg_state::absent, {}};
	}

	// One-shot export mode: write the database back out to content fixtures.
	struct export_content_arg
	{
		arg_state             state{arg_state::absent};
		std::filesystem::path dir;
	};

	export_content_arg export_content_from_args(int argc, char** argv)
	{
		for(int i = 1; i < argc; ++i)
		{
			if(std::string{argv[i]} != "--export-content")
			{
				continue;
			}
			if(i + 1 >= argc || looks_like_a_flag(std::string{argv[i + 1]}))
			{
				return {arg_state::malformed, {}};
			}
			return {arg_state::ok, std::filesystem::path{argv[i + 1]}};
		}
		return {arg_state::absent, {}};
	}

	// --create-admin runs before Wt::WServer exists (see main()'s comment), so
	// it cannot ask the server for its resolved app root and must reproduce
	// Wt's own resolution order instead: the --approot command-line option,
	// else $WT_APP_ROOT, else empty — which is exactly what
	// Wt::WServer::appRoot() falls back to (WServer.C's configuration(),
	// which only consults WT_APP_ROOT when appRoot_ is otherwise empty; there
	// is no further fallback to the working directory despite what --help
	// text for the connector's --approot option suggests). An empty path
	// joined with "northtown.db" below is itself equivalent to a bare
	// relative filename, i.e. resolved against the process's current
	// directory — so this matches the server's behaviour when --approot is
	// omitted entirely, without duplicating Wt's own option parser.
	//
	// A malformed --approot here is worse than the malformed cases above: it
	// doesn't just skip provisioning or fall back to a default directory, it
	// *succeeds*, silently, against whatever "empty path" resolves to (the
	// process's cwd) — printing a claim link for a database the real server
	// will never open, because a later run with a correct --approot looks
	// somewhere else entirely. That failure mode has no analogue on the
	// normal server path: there, --approot is Wt's own option, parsed by
	// Wt::WServer's constructor before any of this code runs, and it already
	// refuses a missing or swallowed value loudly (confirmed by hand: a
	// trailing --approot fails with "the required argument for option
	// '--approot' is missing", and --approot immediately before another flag
	// fails too, because that flag's own name gets consumed as the approot
	// value and something further down ends up unset). This function is only
	// ever called from the one-shot branch below, never from the normal
	// startup path, so adding the same guard here cannot disagree with Wt's
	// — it fills the one path Wt never gets a chance to check.
	struct approot_arg
	{
		arg_state state{arg_state::absent};
		// Populated for both `ok` (the flag's own value) and `absent` (the
		// $WT_APP_ROOT-or-empty fallback below); meaningless when state ==
		// malformed, which the caller must check and fail on first.
		std::filesystem::path path;
	};

	approot_arg approot_from_args(int argc, char** argv)
	{
		for(int i = 1; i < argc; ++i)
		{
			if(std::string{argv[i]} != "--approot")
			{
				continue;
			}
			if(i + 1 >= argc || looks_like_a_flag(std::string{argv[i + 1]}))
			{
				return {arg_state::malformed, {}};
			}
			return {arg_state::ok, std::filesystem::path{argv[i + 1]}};
		}
		if(const char* env = std::getenv("WT_APP_ROOT"))
		{
			return {arg_state::absent, std::filesystem::path{env}};
		}
		return {arg_state::absent, {}};
	}
} // namespace

int main(int argc, char** argv)
{
	try
	{
		// libvips, once, before any thread can reach an upload.
		media::init_vips();

		// One-shot: create the first administrator and exit. Handled here,
		// before Wt::WServer is even constructed — not just before
		// server.run() — because WServer's constructor unconditionally
		// validates --docroot and a listen address, and provisioning an
		// account has nothing to do with either. Without this, a coach
		// running --create-admin on a fresh host hits "Document root was not
		// set" instead of anything about the account, and Task 17's e2e setup
		// (which only ever passes --approot) could not use this mode at all.
		// Deliberately in main() rather than in the application constructor,
		// which is where altinf does the equivalent — there it fires on a
		// user's first HTTP request, so a misconfiguration surfaces as a
		// broken page rather than a failed start. Everything else this
		// project does at boot fails at boot, and this matches.
		if(const auto admin_arg = create_admin_from_args(argc, argv); admin_arg.state != arg_state::absent)
		{
			// A malformed --create-admin must fail here rather than fall
			// through to a normal server start: the two look identical to a
			// two-state parser (there is no username either way), but one of
			// them is an operator's mistake that deserves a loud answer, not
			// a silently-running server.
			if(admin_arg.state == arg_state::malformed)
			{
				std::cerr << "--create-admin requires a username as the next argument, and that "
				             "argument must not itself start with '-' (looks like another flag).\n";
				return 1;
			}

			const auto& admin_username = admin_arg.username;

			const auto approot_arg = approot_from_args(argc, argv);
			if(approot_arg.state == arg_state::malformed)
			{
				std::cerr << "--approot requires a path as the next argument, and that argument must "
				             "not itself start with '-' (looks like another flag).\n";
				return 1;
			}
			const auto app_root = approot_arg.path;
			const auto db_path  = (app_root / "northtown.db").string();

			auth::user_db users{db_path};

			const auto created =
			  users.create_user(admin_username, admin_username, auth::role::admin, auth::actor::system());
			if(!created.has_value())
			{
				switch(created.error())
				{
				case auth::create_error::username_taken:
					std::cerr << "--create-admin: an account named '" << admin_username
					          << "' already exists. No claim link was created.\n";
					break;
				case auth::create_error::invalid_username:
					std::cerr << "--create-admin: '" << admin_username
					          << "' is not a usable username. Use lowercase letters, digits, and "
					             ". - _ only, at most 64 characters.\n";
					break;
				case auth::create_error::invalid_display_name:
				case auth::create_error::display_name_taken:
					// The account is named after its username.
					std::cerr << "--create-admin: '" << admin_username
					          << "' cannot be the account's display name: " << created.error().sentence
					          << " Choose another username.\n";
					break;
				case auth::create_error::not_permitted:
					// Unreachable from here: --create-admin acts as
					// auth::actor::system(), which user_db exempts from the
					// actor and ceiling checks. Handled so the switch stays exhaustive.
					std::cerr << "--create-admin: refused by the account layer.\n";
					break;
				case auth::create_error::none:
					break;
				}
				return 1;
			}

			// No password is set here and none is read from the environment.
			// The account is finished through the same claim link every other
			// member uses, so there is one provisioning mechanism rather than
			// two — and no password ever passes through a shell history.
			std::cout << "created admin account '" << admin_username << "'\n";
			std::cout << "claim link: " << paths::claim_prefix << created->claim_token << "\n";
			std::cout << "This link works once and expires in " << auth::claim_lifetime_days
			          << " days. Open it on the running site to choose a password.\n";
			return 0;
		}

		// Runs and exits, like --create-admin. It needs only the database, so
		// it deliberately does not stand up a server — provisioning a docroot
		// and a listen address to write four files would make the command
		// unusable on a host that has neither, which is every host a coach
		// would run it on to take a snapshot off a backup copy.
		if(const auto exp = export_content_from_args(argc, argv); exp.state != arg_state::absent)
		{
			// Malformed must fail here rather than fall through to a normal
			// server start, for the reason --create-admin's equivalent does:
			// the two are indistinguishable to a two-state parser, but one of
			// them is an operator's mistake that deserves a loud answer.
			if(exp.state == arg_state::malformed)
			{
				std::cerr << "--export-content requires a destination directory as the next argument, and that "
				             "argument must not itself start with '-' (looks like another flag).\n";
				return 1;
			}

			const auto approot_arg = approot_from_args(argc, argv);
			if(approot_arg.state == arg_state::malformed)
			{
				std::cerr << "--approot requires a path as the next argument, and that argument must "
				             "not itself start with '-' (looks like another flag).\n";
				return 1;
			}

			// The database has to already exist.
			//
			// content_db's constructor CREATES the file it is handed and
			// migrates an empty schema into it, so a mistyped --approot does
			// not fail — it quietly manufactures an empty database, exports
			// four empty collections over the real fixtures, and reports
			// success with exit 0. Exporting content out of a database this
			// command created a millisecond earlier is meaningless by
			// construction, and that is exactly the typo's signature.
			//
			// This is the second of two guards, deliberately. admin::export_content
			// also refuses to write 0 pages over a populated destination, which
			// covers the dashboard button and an approot that exists but holds
			// the wrong database. Either one alone leaves a hole; the failure
			// they prevent destroys the only hand-written copy of the site's
			// content.
			const auto db_file = approot_arg.path / "northtown.db";
			if(!std::filesystem::exists(db_file))
			{
				std::cerr << "--export-content: no database at '" << db_file.string()
				          << "'. Nothing was exported. Check --approot: exporting would otherwise create an "
				             "empty database there and write empty fixtures over your content.\n";
				return 1;
			}

			content_db db{db_file.string()};
			const auto result = admin::export_content(db, exp.dir);
			for(const auto& error: result.errors)
			{
				std::cerr << error << '\n';
			}
			if(!result.errors.empty())
			{
				return 1;
			}
			std::cout << "content: exported " << result.pages << " pages, " << result.robots << " robots, "
			          << result.sponsors << " sponsors, " << result.events << " events to " << exp.dir << '\n';
			return 0;
		}

		Wt::WServer server{argc, argv};

		const auto app_root    = std::filesystem::path{server.appRoot()};
		const auto db_path     = (app_root / "northtown.db").string();
		const auto content_dir = app_root / "content";

		const auto media_dir_arg = media_dir_from_args(argc, argv);
		if(media_dir_arg.state == arg_state::malformed)
		{
			std::cerr << "--media-dir requires a path as the next argument, and that argument must "
			             "not itself start with '-' (looks like another flag).\n";
			return 1;
		}
		const auto media_dir = media_dir_arg.state == arg_state::ok ? media_dir_arg.path : app_root / "media";

		// Front-load seeding and scanning so a broken fixture aborts boot
		// loudly rather than surfacing on a user's first request.
		{
			// The auth domain first: user_db is otherwise opened per session,
			// so a database it cannot open would throw on every request
			// instead of stopping the start. Opened and closed here, it
			// aborts boot with that message as "fatal: ...", and its tables
			// exist before any read-only session lookup runs.
			{
				auth::user_db users{db_path};
			}
			// The documents domain too, created here before the server takes
			// a request: /document/<id> opens it per request through
			// documents::read_only_lookup, which never migrates, so its
			// tables must already be there.
			{
				documents::document_db documents_store{db_path};
			}
			// Every other domain opened once here as well, so a database stamped
			// by another build (db::migrator::run refuses a version above what
			// this build knows) stops the start with "fatal: ..." rather than
			// failing a visitor's session later.
			{
				tasks::task_db            tasks_store{db_path};
				contact_db                contact_store{db_path};
				admin::draft_db           drafts{db_path};
				admin::revision_db        revisions{db_path};
				media::tray_db            tray{db_path};
				mail::queue               outbox{db_path};
				attendance::attendance_db attendance_store{db_path};
			}
			content_db db{db_path};
			// seed_from_directory silently no-ops on a non-empty database (see its
			// own comment on why: staging semantics need that guard so a bad
			// fixture's partial write is never made permanent). Silent is right
			// for the code path; silent at this log is not — without it, an
			// operator edits a fixture, restarts, sees nothing change, and the
			// obvious next move is deleting the database, taking every contact
			// submission with it.
			//
			// Which is why this line no longer suggests deleting it. The admin
			// CMS is how content changes on a running site now, and
			// --export-content is how those changes get back into content/ —
			// the direction that used to be missing, and the only reason
			// "delete the database" ever looked like the answer.
			if(db.page_count() > 0)
			{
				std::cout << "content: database already seeded; fixtures not re-read. Edit content through "
				             "/admin on the running site, and use --export-content <dir> to write it back "
				             "out to fixtures. Do NOT delete "
				          << db_path << ": it also holds every contact submission.\n";
			}
			const auto seeded = content::seed_from_directory(db, content_dir);
			for(const auto& error: seeded.errors)
			{
				std::cerr << error << "\n";
			}
			if(seeded.pages > 0)
			{
				std::cout << "seeded " << seeded.pages << " pages, " << seeded.sections << " sections, " << seeded.robots
				          << " robots, " << seeded.sponsors << " sponsors, " << seeded.events << " events\n";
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

		// One writer for the whole process, exactly as the rate limiters below
		// are one instance each: its mutex serialises manifest writes, and a
		// writer built per session would give every browser tab its own lock,
		// which is not a lock. Declared here, in the same scope as `server`, so
		// it outlives every session the server creates — and with its own
		// media_db connection, separate from the one the startup scan used and
		// already out of scope, since the writer's re-scan on save needs a
		// connection that outlives it too.
		media_db               media_store{db_path};
		media::manifest_writer manifest{media_store, media_dir};

		// An entry still naming media/pending/ is an upload interrupted after
		// its entry was saved and before it was published to media/img/ (see
		// media_store.hpp). Finished here, after the startup scan, because
		// finishing writes the manifest and needs the writer. Counts only: a
		// key or a filename can name a person, and this is a log.
		{
			const auto before     = manifest.load();
			const auto unfinished = std::ranges::count_if(
			  before.document.assets, [](const asset_entry& a) { return media::is_pending_path(a.path); });
			if(unfinished > 0)
			{
				const auto errors = media::finish_pending_uploads(manifest, media_dir);
				for(const auto& error: errors)
				{
					std::cerr << "media: " << error << "\n";
				}
				std::cout << "media: " << unfinished << " unfinished upload(s) found at startup, "
				          << (static_cast<long>(unfinished) - static_cast<long>(errors.size())) << " finished\n";
			}
		}

		// Every listed image's width and height, for the <img> that draws it
		// (no layout shift), and its smaller copy for a gallery's srcset.
		// Uploads make both; this does what came before them and a
		// hand-written manifest. After the scan above, and after the unfinished uploads, whose entries name
		// img/ only now. One save through the writer, backed up. Counts only.
		{
			const auto sized = media::fill_in_image_sizes(manifest, media_dir);
			for(const auto& error: sized.errors)
			{
				std::cerr << "media: " << error << "\n";
			}
			if(sized.filled > 0)
			{
				std::cout << "media: recorded the size of " << sized.filled << " image(s)\n";
			}
			if(sized.copies > 0)
			{
				std::cout << "media: made a smaller copy of " << sized.copies << " image(s)\n";
			}
		}

		auto media_serving = std::make_shared<media_resource>(media_dir);
		server.addResource(media_serving, std::string{paths::media_prefix});

		// Task attachments, from <media_dir>/tasks — outside git like the
		// rest of media/. Mirrors media_serving immediately above: same
		// media_dir, a resource-per-prefix, mounted before any session
		// exists. Unlike media_serving, this one also takes db_path: task
		// attachments live behind the members gate, and handleRequest opens
		// its own auth::user_db per request to check the session cookie
		// against it.
		auto attachment_serving = std::make_shared<attachment_resource>(media_dir, db_path);
		server.addResource(attachment_serving, std::string{paths::attachment_prefix});

		// Team documents' downloads, from <media_dir>/documents. Like
		// attachment_serving: its own read-only user_db per request for the
		// session cookie, and the document's row read fresh (its roles) on
		// every request too. /document/, never /documents/: a resource under
		// that would stop Wt's httpd handing the bare /documents page to the
		// app (the /attendance trap).
		auto document_serving = std::make_shared<document_resource>(media_dir, db_path);
		server.addResource(document_serving, std::string{paths::document_prefix});

		// The admin-only preview of image files no image-list entry names,
		// for the dashboard's thumbnails. Like attachment_serving it opens its
		// own read-only user_db per request; unlike it, it also re-reads
		// media/manifest.json on every request, never a cached copy.
		auto unlisted_serving = std::make_shared<unlisted_resource>(media_dir, db_path);
		server.addResource(unlisted_serving, std::string{paths::unlisted_prefix});

		// The door terminal's endpoint (attendance spec §4), POST only. Like
		// attachment_serving it opens its own store per request; it
		// authenticates by the terminal's key, never a session cookie, and
		// must reach the app through Caddy, never be file-served.
		auto terminal_serving = std::make_shared<terminal_resource>(db_path);
		server.addResource(terminal_serving, std::string{paths::attendance_terminal_path});

		// The no-JavaScript theme switch. Stateless: it needs neither the
		// database nor a session, only the request.
		auto theme_serving = std::make_shared<theme_resource>();
		server.addResource(theme_serving, std::string{paths::theme_prefix});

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

		// Read once, here, and reused everywhere the site needs to know its own
		// host: mail::service needs it to build unsubscribe/verification links,
		// and northtown_app needs the same value to hand to members_section for
		// the confirmation link it sends. A second std::getenv call in either
		// place risks the two disagreeing if the environment is ever read
		// between them.
		//
		// Blankness, shape and the fallback all live in site_url::resolve
		// (src/site_url.hpp), deliberately NOT here: no test target compiles
		// or links this file, so a rule decided in main.cpp is unobservable
		// without standing up a server — which is how the shape of this value
		// went unchecked while its blankness and its length were both
		// reasoned about. tests/test_site_url.cpp pins every rule.
		//
		// A malformed value WARNS and the site starts anyway, with the value
		// as configured; site_url::resolve carries the argument for that and
		// for refusing to repair it. The one line goes to stderr because the
		// consumer whose failure is silent is the claim-link QR: the student
		// holding the phone lands nowhere and has no error to report, so the
		// only place the mistake can surface is the operator's terminal, on
		// the deploy that introduced it.
		const auto resolved_site_url = site_url::resolve(std::getenv("NORTHTOWN_SITE_URL"));
		if(resolved_site_url.warning.has_value())
		{
			std::cerr << *resolved_site_url.warning << "\n";
		}
		std::string site_url = resolved_site_url.value;

		// The contact form's per-IP cap. An override exists for the e2e suite
		// (one IP, one shared server) and must not be set in production; the
		// one line says so on the terminal of any deploy that sets it. The
		// rule itself is contact::resolve_max_per_hour, pinned by
		// tests/test_contact_guard.cpp.
		const auto contact_limit = contact::resolve_max_per_hour(std::getenv("NORTHTOWN_CONTACT_MAX_PER_HOUR"));
		if(contact_limit.message.has_value())
		{
			std::cerr << *contact_limit.message << "\n";
		}
		northtown_app::set_contact_max_per_hour(contact_limit.max_per_hour);

		// The sign-in per-address cap (shared with the forgot-password form),
		// overridable for the same reason and with the same rule: the e2e
		// suite signs in from one address well over a hundred times an hour.
		const auto sign_in_limit = contact::resolve_sign_in_max_per_hour(std::getenv("NORTHTOWN_SIGNIN_MAX_PER_HOUR"));
		if(sign_in_limit.message.has_value())
		{
			std::cerr << *sign_in_limit.message << "\n";
		}
		northtown_app::set_sign_in_max_per_hour(sign_in_limit.max_per_hour);

		// The longest a signed-in tab waits between ticks
		// (resources/js/live_updates.js): NORTHTOWN_E2E_LIVE_PERIOD_MS holds
		// the 5 s and 60 s periods to at most its value, so the e2e suite need
		// not wait a minute for the bell. Test-only, like
		// NORTHTOWN_E2E_GOOGLE_BASE, said on stderr whenever it is set, and
		// ignored unless NORTHTOWN_SIGNIN_MAX_PER_HOUR (the suite's) is too.
		const auto live_ceiling = ui::resolve_live_period_ceiling(std::getenv(ui::live_period_variable.data()),
		                                                          std::getenv("NORTHTOWN_SIGNIN_MAX_PER_HOUR"));
		if(live_ceiling.message.has_value())
		{
			std::cerr << *live_ceiling.message << "\n";
		}
		northtown_app::set_live_period_ceiling_ms(live_ceiling.ceiling_ms);

		// Signing in with Google (spec 2026-12-08-google-sign-in), from
		// wt_config.xml's three google-oauth2 settings. Null, said once on
		// stderr, while they are unset or the redirect path is empty or "/";
		// then no Google control renders and nothing answers but the 404.
		// NORTHTOWN_E2E_GOOGLE_BASE points it at the e2e suite's fake Google
		// (test-only, and said on stderr). Held here, for the server's
		// lifetime: every session's render_context points at it.
		const auto google = auth::google_sign_in::from_config();
		northtown_app::set_google(google.get());
		if(!google)
		{
			// Turned off with accounts linked: each Google-only one has no
			// way in until a claim link, a reset or Google again. One line,
			// a count only (who is tier 2).
			auth::user_db users{db_path};
			if(const auto warning = auth::google_off_warning(users.google_only_count()))
			{
				std::cerr << *warning << "\n";
			}
		}
		// The site's own answer at Google's redirect path (a cancel comes
		// back to the page that pressed), and the finish step, which only the
		// pressing browser's nonce cookie can take (Task 3 fix round 1). Like
		// /attachment/, both must reach the app through Caddy.
		std::shared_ptr<auth::google_callback_resource> google_callback;
		std::shared_ptr<auth::google_finish_resource>   google_finish;
		if(google)
		{
			google_callback = std::make_shared<auth::google_callback_resource>(*google);
			server.addResource(google_callback, google->callback_path());
			google_finish = std::make_shared<auth::google_finish_resource>(db_path);
			server.addResource(google_finish, google->finish_path());
		}

		// Constructed here, before the entry point is registered, so the entry
		// point lambda can capture it by reference the same way it already
		// captures `manifest` — every session shares this one instance, the
		// same way every session shares one manifest::writer. Its background
		// thread is not started until start() below, after every resource is
		// mounted and immediately before the server takes over: a queued
		// message written during startup is picked up by the first tick, and a
		// failure to start mail must not stop the site from serving pages.
		// Two sources, environment first. wt_config.xml is seeded into the
		// data volume rather than baked into the image, so an operator can
		// write these settings down and have them survive a restart — but a
		// deployment already passing them as `docker run -e` must keep
		// behaving identically, which is what the precedence guarantees. See
		// mail::prefer_environment for why a blank environment value counts
		// as unset.
		//
		// readConfigurationProperty is safe to hand a credential: the only
		// property Wt ever writes to a log is `appRoot`, on a name collision
		// (Configuration.C's LOG_WARN), and these names never collide with it.
		const auto read_setting = mail::prefer_environment(
		  [](const char* name) {
			  const char* value = std::getenv(name);
			  return value == nullptr ? std::string{} : std::string{value};
		  },
		  [&server](const char* name) {
			  std::string value;
			  return server.readConfigurationProperty(name, value) ? value : std::string{};
		  });
		mail::service mail_service{mail::config_from(read_setting), db_path, site_url};

		// The team's time zone (attendance spec §3), from the same two
		// sources. Unset or unknown is allowed to start — the rest of the site
		// does not need it — but every attendance screen and the terminal
		// endpoint refuse until it names a zone, and never fall back to UTC.
		{
			const auto zone_name = read_setting(std::string{attendance::timezone_setting}.c_str());
			attendance::set_team_zone_name(zone_name);
			if(!attendance::team_zone().has_value())
			{
				std::cerr << "attendance: " << attendance::timezone_setting
				          << (zone_name.empty() ? std::string{" is not set"}
				                                : " names no time zone this server knows (\"" + zone_name + "\")")
				          << "; attendance is unavailable until it is an IANA name such as America/Chicago"
				          // The digest's zone is NORTHTOWN_DIGEST_TZ, then this
				          // setting, then America/Chicago (mail::config_from):
				          // with the first unset, this one decides it too.
				          << (!read_setting("NORTHTOWN_DIGEST_TZ").empty() ? std::string{}
				              : zone_name.empty()
				                ? std::string{"; NORTHTOWN_DIGEST_TZ is not set either, so the task and contact "
				                              "digests use America/Chicago"}
				                : std::string{"; NORTHTOWN_DIGEST_TZ is not set, so the task and contact digests "
				                              "use this unknown zone too, which prints their times in UTC"})
				          << "\n";
			}
		}

		// The digest source: who is owed a task digest each tick, and what it
		// should say. The composition itself lives in tasks::digest_recipients
		// — mail/ depends on neither tasks/ nor auth/, and its two egress gates
		// (a verified address, a role that still holds use_task_board) are
		// reachable by a test there and by nothing here.
		//
		// Its own task_db and user_db, opened per tick and NOT the
		// request-scoped ones: this runs on the sending thread, and a
		// Wt::Dbo::Session is neither thread-safe nor safe to hold open for
		// weeks across other sessions' writes.
		//
		// `due` is the service's own question, handed straight through: it
		// closes over the tick's clock and the outbox's watermark rows, and
		// digest_recipients asks it before it reads anything off the board, so
		// a member whose time has not come costs nothing but a role check and
		// an address lookup.
		mail_service.set_task_digest_source([db_path](const mail::digest_due_predicate& due) {
			tasks::task_db tasks_store{db_path};
			auth::user_db  users{db_path};
			return tasks::digest_recipients(tasks_store, users, due);
		});

		server.addEntryPoint(Wt::EntryPointType::Application, [db_path, &manifest, media_dir, &mail_service,
		                                                       site_url](const Wt::WEnvironment& env) {
			return std::make_unique<northtown_app>(env, db_path, manifest, media_dir, mail_service, site_url);
		});
		mail_service.start();

		server.run();
	}
	catch(const std::exception& e)
	{
		std::cerr << "fatal: " << e.what() << "\n";
		return 1;
	}
	return 0;
}
