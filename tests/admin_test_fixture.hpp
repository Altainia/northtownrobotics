#pragma once

#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WEvent.h>
#include <Wt/WFormWidget.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <system_error>

#include "widgets/modal_dialog.hpp"

#include "admin/entity_snapshot.hpp"
#include "admin/page_editor.hpp"
#include "admin/revision_db.hpp"
#include "admin/draft_db.hpp"
#include "media/tray_db.hpp"
#include "auth/role.hpp"
#include "auth/user_db.hpp"
#include "sign_in_fixture.hpp"
#include "mail/config.hpp"
#include "mail/mail_service.hpp"
#include "media/manifest_writer.hpp"
#include "tasks/task_db.hpp"
#include "widgets/render_context.hpp"
#include "temp_path.hpp"

namespace
{
	// Widgets need an application context to construct; without one the process
	// segfaults rather than failing a check. Same pattern as
	// tests/test_staff_section.cpp.
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// The widget carrying a given DOM id, or null.
	//
	// Wt's own find() searches objectName, not id, and these screens set ids
	// because ids are what a <label for>, an aria-describedby and an e2e
	// selector all address. Walking the tree is what lets a test drive the real
	// controls — type into the field a coach types into, press the button a
	// coach presses — rather than assert on rendered HTML and hope the wiring
	// behind it does what the markup implies.
	template<class T>
	T* find_by_id(Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return dynamic_cast<T*>(&root);
		}
		for(auto* const child: root.children())
		{
			if(child == nullptr)
			{
				continue;
			}
			if(auto* const found = find_by_id<T>(*child, id); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}

	// Presses the control a coach would press. Note that a handler which
	// rebuilds its own container invalidates every pointer found before the
	// click, so anything needed afterwards has to be found again.
	void click(Wt::WWidget& root, const std::string& id)
	{
		auto* const button = find_by_id<Wt::WPushButton>(root, id);
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
	}

	// A popup's visible Close, as the browser answers it. The click itself
	// has no server half (dialog.js decides whether to close or to ask
	// first), so a test does what the browser does on a clean dialog:
	// reports the close, for the current open.
	void close_dialog_in_browser(Wt::WWidget& root, const std::string& dialog_id)
	{
		auto* const dialog = find_by_id<ui::modal_dialog>(root, dialog_id);
		REQUIRE(dialog != nullptr);
		REQUIRE(dialog->is_open());
		dialog->browser_closed().emit(dialog->open_serial());
		REQUIRE_FALSE(dialog->is_open());
	}

	void type_into(Wt::WWidget& root, const std::string& id, const std::string& value)
	{
		auto* const control = find_by_id<Wt::WFormWidget>(root, id);
		REQUIRE(control != nullptr);
		control->setValueText(Wt::WString::fromUTF8(value));
	}

	// Empty when no such element exists, so a caller can assert on the absence
	// of a message as readily as on its text.
	std::string text_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const text = find_by_id<Wt::WText>(root, id);
		return text == nullptr ? std::string{} : text->text().toUTF8();
	}

	// Every database a render_context holds a reference to, in one place, so a
	// test can name only what it cares about.
	//
	// This is a lot of scaffolding, and the temptation is to skip it and let the
	// browser checks cover the admin screens instead. That was the state
	// test_admin_shell.cpp shipped in first, and it meant the one function
	// deciding which /admin/* paths answer and which become the site's 404 had
	// no test at all: turning its default arm into "render a dashboard" left
	// ctest entirely green.
	//
	// One file for all five, exactly as the running application does it, rather
	// than five ":memory:" databases: separate databases would give each wrapper
	// a private schema, so nothing here would exercise the migrator's shared
	// baseline — which is the arrangement production actually runs.
	struct editor_fixture
	{
		std::filesystem::path  db_path;
		std::filesystem::path  media_root;
		content_db             content;
		media_db               media;
		contact_db             contact_store;
		auth::user_db          users;
		admin::revision_db     revisions;
		media::tray_db         tray;
		admin::draft_db        drafts;
		media::manifest_writer manifest;
		tasks::task_db         tasks_store;
		// Unconfigured (mail_cfg is default-constructed), exactly as
		// test_members_section.cpp's own fixtures build one: no admin test here
		// exercises outbound mail, only render_context's requirement that a
		// mail::service& exists to hand to members_section.
		mail::config          mail_cfg;
		mail::service         mail_service;
		contact::rate_limiter contact_limiter{10};
		contact::rate_limiter login_ip_limiter{100};
		contact::rate_limiter login_username_limiter{10};
		contact::rate_limiter email_limiter{5};
		contact::rate_limiter reset_limiter{5};
		auth::session_data    session;
		// When set, context() hands this tray to the screens instead of
		// `tray`: a tray on another database, so what a screen's checks read
		// (this one) and what draft_db::save finds under its lock (`tray`'s
		// database) can differ, as they do when a Delete lands between them.
		media::tray_db* tray_override{nullptr};

		explicit editor_fixture(const std::string& stem = "admin-test"):
		  db_path{test_support::unique_temp_path(stem).string() + ".sqlite3"},
		  // Beside the database file and named after it, so a leaked directory
		  // is traceable to the test that leaked it.
		  media_root{db_path.string() + "-media"},
		  content{db_path.string()},
		  media{db_path.string()},
		  contact_store{db_path.string()},
		  users{db_path.string()},
		  revisions{db_path.string()},
		  tray{db_path.string()},
		  drafts{db_path.string()},
		  manifest{media, media_root},
		  tasks_store{db_path.string()},
		  mail_service{mail_cfg, db_path.string(), "https://northtownrobotics.com"}
		{
			// media_root MUST stay under the system temp directory: the
			// destructor below recursively deletes it, and media_root's own
			// construction above is only safe because db_path is built the
			// same way. Both use operator/ to append onto
			// temp_directory_path(), and operator/ silently DISCARDS the
			// left-hand operand whenever the right-hand argument is itself an
			// absolute path — so a `stem` beginning with '/' would put
			// media_root anywhere on the filesystem, not under temp, and
			// remove_all() would follow it there. weakly_canonical resolves
			// ".." segments first so this cannot be fooled by a stem that
			// walks back out of the temp directory either. REQUIRE, not an
			// error return: this is test-only code, and a violation here
			// means the next line is a way to delete something that matters,
			// which must stop the run rather than be silently tolerated.
			const auto canonical_temp  = std::filesystem::weakly_canonical(std::filesystem::temp_directory_path());
			const auto canonical_media = std::filesystem::weakly_canonical(media_root);
			const auto mismatch_at = std::mismatch(canonical_temp.begin(), canonical_temp.end(), canonical_media.begin(),
			                                       canonical_media.end());
			REQUIRE(mismatch_at.first == canonical_temp.end());

			// img/ exists from the start: validate_manifest checks that an
			// asset's file is on disk, and a test that adds an asset should not
			// have to remember to create the directory first.
			std::filesystem::create_directories(media_root / "img");
		}

		~editor_fixture()
		{
			std::error_code ec;
			std::filesystem::remove(db_path, ec);
			// NEVER the real media directory. media_root is always under
			// temp_directory_path() by construction above; if that ever stops
			// being true, this line becomes a way to delete student
			// photographs.
			std::filesystem::remove_all(media_root, ec);
		}

		editor_fixture(const editor_fixture&)            = delete;
		editor_fixture& operator=(const editor_fixture&) = delete;

		render_context context()
		{
			return render_context{.content                = content,
			                      .media                  = media,
			                      .contact_store          = contact_store,
			                      .contact_limiter        = contact_limiter,
			                      .users                  = users,
			                      .session                = session,
			                      .revisions              = revisions,
			                      .tray                   = tray_override != nullptr ? *tray_override : tray,
			                      .drafts                 = drafts,
			                      .login_ip_limiter       = login_ip_limiter,
			                      .login_username_limiter = login_username_limiter,
			                      .source_ip              = "127.0.0.1",
			                      // Empty callables rather than nullptr: a null
			                      // std::function throws when invoked, and a
			                      // widget that signs someone in must not be the
			                      // thing that discovers the fixture left them
			                      // unset.
			                      .on_signed_in  = [](const std::string&) {},
			                      .on_signed_out = [this] { signed_out = true; },
			                      .manifest      = manifest,
			                      .media_dir     = media_root,
			                      .tasks_store   = tasks_store,
			                      .mail          = mail_service,
			                      .site_url      = "https://northtownrobotics.com",
			                      .email_limiter = email_limiter,
			                      .reset_limiter = reset_limiter,
			                      .refresh_notifications =
			                        [this] {
				                        ++notification_refreshes;
				                        if(on_notification_refresh)
				                        {
					                        on_notification_refresh();
				                        }
			                        },
			                      .formats = formats};
		}

		// An image file on disk, so validate_manifest accepts an asset naming
		// it. The bytes are not a real image; nothing in the manifest path
		// decodes them.
		void write_media_file(const std::string& relative_to_media_root) const
		{
			std::ofstream out{media_root / relative_to_media_root, std::ios::binary};
			out << "a real file";
		}

		// Put a manifest on disk and scan it in, so a screen opens onto
		// something rather than an empty store.
		media::save_result seed_manifest(const media::manifest_document& document)
		{
			return manifest.save(document, manifest.load().on_disk_text);
		}

		// A manifest listing `keys`, a file each under img/, and giving
		// `places` their words.
		media::save_result seed_described(const std::vector<std::string>& keys,
		                                  std::vector<media::place_entry> places = {})
		{
			media::manifest_document doc;
			for(const auto& key: keys)
			{
				write_media_file("img/" + key + ".png");
				doc.assets.push_back(
				  asset_entry{.id = 0, .key = key, .path = "img/" + key + ".png", .width = 0, .height = 0});
			}
			doc.places = std::move(places);
			return seed_manifest(doc);
		}

		long long add_page(const std::string& slug, bool published)
		{
			page_entry p;
			p.slug      = slug;
			p.title     = "Title " + slug;
			p.nav_label = "Nav " + slug;
			p.nav_order = 1;
			p.published = published;
			return content.add_page(p);
		}

		long long add_section(long long page_id, int ordinal, const std::string& type)
		{
			section_entry s;
			s.page_id = page_id;
			s.ordinal = ordinal;
			s.type    = type;
			return content.add_section(s);
		}

		// A REAL account in the auth database, with the session filled from
		// its row exactly as a sign-in fills it.
		//
		// Screens that delete something re-read this row immediately before
		// they write, so a session invented by hand — capabilities assigned
		// to a user_id with no row behind it — is a session those screens
		// now (correctly) refuse to act for. Tests that press a delete
		// control must sign in through here.
		long long sign_in_as(auth::role r, const std::string& username = "editor",
		                     const std::string& display_name = "The Editor")
		{
			const auto created = users.create_user(username, display_name, r, auth::actor::system());
			REQUIRE(created.has_value());
			REQUIRE(sign_in_for_test(users, created->user_id, session));
			return created->user_id;
		}

		// A second manage_users holder, so that demoting or removing the
		// signed-in one is not refused by the last-manager guard. Without it
		// a test would be asserting against a role change that never
		// happened, which passes for the wrong reason.
		void ensure_second_manager()
		{
			const auto created =
			  users.create_user("keeper-" + std::to_string(keeper_serial), "Keeper " + std::to_string(keeper_serial),
			                    auth::role::admin, auth::actor::system());
			++keeper_serial;
			REQUIRE(created.has_value());
		}

		// What another administrator does to somebody else's account while
		// their tab is still open: the ROW changes and the session struct is
		// left exactly as it was.
		void demote(long long user_id, auth::role r)
		{
			ensure_second_manager();
			REQUIRE(users.change_role(user_id, r, auth::actor::system()) == auth::admin_error::none);
		}

		void remove_account(long long user_id)
		{
			ensure_second_manager();
			REQUIRE(users.remove_user(user_id, auth::actor::system()) == auth::admin_error::none);
		}

		// Set by the on_signed_out callback context() hands out, so a test
		// can tell "refused" from "signed out" — the two outcomes a removed
		// account and a demoted one must not share.
		bool signed_out{false};
		int  keeper_serial{0};
		// Counted by the refresh_notifications callback context() hands
		// out, and an optional hook run inside it, so a test can check not
		// only that a screen asked for a badge refresh but what was already
		// true at the moment it asked.
		int notification_refreshes{0};
		// What render_context::formats refers to: the signed-out default
		// (month first, 12-hour) unless a test changes it.
		display::date_format  formats{};
		std::function<void()> on_notification_refresh;

	private:
		// Distinguishes two fixtures built in one process. Without it, a test
		// file with two live fixtures would have both wrappers opening the same
		// file, and the second's inserts would land in the first's tables.
	};
	// A draft of `page_id` as a Save draft writes one: the live page and its
	// sections, changed by `edit`, with `placements` and `album_states`,
	// saved by `by` and started from revision `based_on`. Inserted, or over
	// the draft already there.
	void save_page_draft(editor_fixture& fx, long long page_id,
	                     const std::function<void(admin::page_snapshot&)>& edit       = {},
	                     std::vector<admin::placement>                     placements = {},
	                     std::vector<admin::album_state> album_states = {}, long long by = 0, long long based_on = 0)
	{
		auto page = fx.content.find_page_by_id(page_id);
		REQUIRE(page.has_value());
		admin::page_snapshot snap{*page, fx.content.load_sections(page_id)};
		if(edit)
		{
			edit(snap);
		}
		admin::draft_payload payload;
		payload.snapshot_json = admin::to_json(snap);
		payload.placements    = std::move(placements);
		payload.album_states  = std::move(album_states);
		const auto existing   = fx.drafts.find(admin::entity_kind::page, page_id);
		REQUIRE(fx.drafts.save(admin::entity_kind::page, page_id, payload,
		                       existing ? std::optional<int>{existing->version} : std::nullopt, by,
		                       based_on) == admin::draft_save::saved);
	}
	// The media directory made read-only while it lives, so the image list's
	// save fails (its new file cannot be made) after a step that writes no
	// file has gone through: a publish's descriptions, say. The destructor
	// restores, so declare it after the fixture whose directory it locks. A
	// root process ignores permissions, so the caller is failed instead of
	// silently exercising nothing.
	struct read_only_media
	{
		std::filesystem::path dir;

		explicit read_only_media(std::filesystem::path d): dir{std::move(d)}
		{
			if(::geteuid() == 0)
			{
				FAIL("running as root: permissions are not enforced, so the image list's save cannot be made to "
				     "fail. Run the tests as an ordinary user.");
			}
			std::error_code ec;
			std::filesystem::permissions(dir, std::filesystem::perms::owner_read | std::filesystem::perms::owner_exec,
			                             std::filesystem::perm_options::replace, ec);
			REQUIRE_FALSE(ec);
		}

		read_only_media(const read_only_media&)            = delete;
		read_only_media& operator=(const read_only_media&) = delete;

		~read_only_media()
		{
			std::error_code ec;
			std::filesystem::permissions(dir, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace,
			                             ec);
		}
	};
} // namespace
