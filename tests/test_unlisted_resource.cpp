#include <unistd.h>

#include <Wt/Utils.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>

#include "admin/media_worklist.hpp"
#include "auth/capability.hpp"
#include "auth/session_data.hpp"
#include "media/manifest_document.hpp"
#include "media/unlisted_resource.hpp"
#include "paths.hpp"
#include "webp_fixtures.hpp"

// /unlisted/: the admin-only preview of files no image-list entry names.
// handleRequest itself cannot be driven here (Wt::Http::Response has no public
// constructor; see attachment_resource::hardened_headers), so the decision is
// split into authorized(), resolve() and hardened_headers(), and handleRequest
// does nothing but call them in order. e2e/specs/admin.spec.ts drives the real
// route signed out, as a mentor and as a coach.

namespace
{
	const std::string png_bytes = std::string{"\x89PNG\r\n\x1a\n", 8} + "rest-of-a-png";

	// One directory per test case: ctest runs cases concurrently. `base`
	// holds a file outside the media directory that nothing may reach.
	struct sandbox
	{
		std::filesystem::path base;
		std::filesystem::path root;

		explicit sandbox(const std::string& name):
		  base{std::filesystem::temp_directory_path() /
		       ("ntr-unlisted-resource-" + std::to_string(::getpid()) + "-" + name)},
		  root{base / "media"}
		{
			std::filesystem::remove_all(base);
			std::filesystem::create_directories(root / "img");
			std::filesystem::create_directories(root / "pending");
			write("../outside.png", png_bytes);
		}

		~sandbox()
		{
			std::error_code ec;
			std::filesystem::remove_all(base, ec);
		}

		sandbox(const sandbox&)            = delete;
		sandbox& operator=(const sandbox&) = delete;

		void write(const std::string& relative, const std::string& bytes) const
		{
			std::ofstream out{root / relative, std::ios::binary};
			out << bytes;
		}

		// An image list naming `paths`, written straight to disk: resolve()
		// reads the file itself, so no writer or database is involved.
		void list(const std::vector<std::string>& listed) const
		{
			media::manifest_document doc;
			for(const auto& path: listed)
			{
				asset_entry asset;
				asset.key  = "key." + std::to_string(doc.assets.size());
				asset.path = path;
				doc.assets.push_back(asset);
			}
			write("manifest.json", media::serialise_manifest(doc));
		}
	};

	std::string body_of(unlisted_resource::preview& p)
	{
		return std::string{std::istreambuf_iterator<char>{p.stream}, std::istreambuf_iterator<char>{}};
	}

	std::string header(const std::string& name)
	{
		for(const auto& [key, value]: unlisted_resource::hardened_headers())
		{
			if(key == name)
			{
				return value;
			}
		}
		return "(absent)";
	}
} // namespace

TEST_CASE("signed out, or without administer_site, is the ordinary 404", "[unlisted_resource]")
{
	// A default session is what handleRequest has with no cookie, or with one
	// that did not verify.
	CHECK_FALSE(unlisted_resource::authorized(auth::session_data{}));

	auth::session_data logged_out_with_everything;
	logged_out_with_everything.capabilities = 0xFFFFFFFFU;
	CHECK_FALSE(unlisted_resource::authorized(logged_out_with_everything));

	// Signed in, holding everything EXCEPT administer_site: a mentor, a
	// student, a coach whose role lost it.
	auth::session_data member;
	member.logged_in    = true;
	member.user_id      = 7;
	member.capabilities = 0xFFFFFFFFU & ~auth::to_set(auth::capability::administer_site);
	CHECK_FALSE(unlisted_resource::authorized(member));

	auth::session_data admin;
	admin.logged_in    = true;
	admin.user_id      = 8;
	admin.capabilities = auth::to_set(auth::capability::administer_site);
	CHECK(unlisted_resource::authorized(admin));
}

TEST_CASE("an unlisted image under img/ or pending/ is served with its sniffed type", "[unlisted_resource]")
{
	const sandbox sb{"served"};
	sb.list({});
	sb.write("img/stray.png", png_bytes);
	// The extension lies; the type comes from the bytes.
	sb.write("pending/upload.png", std::string{"\xFF\xD8\xFF\xE0", 4} + "jpeg-ish");

	auto img = unlisted_resource::resolve(sb.root, "/img/stray.png");
	REQUIRE(img.has_value());
	CHECK(img->mime == "image/png");
	CHECK(body_of(*img) == png_bytes);

	auto pending = unlisted_resource::resolve(sb.root, "pending/upload.png");
	REQUIRE(pending.has_value());
	CHECK(pending->mime == "image/jpeg");
}

TEST_CASE("an unlisted WebP is served as image/webp with the media CSP", "[unlisted_resource]")
{
	const sandbox sb{"webp"};
	sb.list({});
	const auto webp = webp_file({{"VP8L", "lossless picture"}});
	// The extension lies; the type comes from the bytes.
	sb.write("img/stray.png", webp);

	auto served = unlisted_resource::resolve(sb.root, "img/stray.png");
	REQUIRE(served.has_value());
	CHECK(served->mime == "image/webp");
	CHECK(body_of(*served) == webp);
	CHECK(header("Content-Security-Policy") == "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	CHECK(header("X-Content-Type-Options") == "nosniff");
}

TEST_CASE("an unlisted SVG is served as it is, as image/svg+xml, with the media CSP", "[unlisted_resource]")
{
	const sandbox sb{"svg"};
	sb.list({});
	// "<svg" well past the first few bytes, behind an editor's comment: a
	// first-bytes read shorter than media::sniff_prefix_bytes would miss it.
	const auto svg = "<!--" + std::string(3000, 'x') +
	                 "--><svg xmlns=\"http://www.w3.org/2000/svg\">"
	                 "<script>alert(1)</script><rect width=\"1\" height=\"1\"/></svg>";
	sb.write("img/hand-placed.svg", svg);

	auto served = unlisted_resource::resolve(sb.root, "img/hand-placed.svg");
	REQUIRE(served.has_value());
	CHECK(served->mime == "image/svg+xml");
	// Uncleaned: a hand-placed file is previewed as placed, under the CSP
	// that makes every served SVG inert — script included.
	CHECK(body_of(*served) == svg);
	CHECK(header("Content-Security-Policy") == "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	CHECK(header("X-Content-Type-Options") == "nosniff");
}

TEST_CASE("a listed image is refused", "[unlisted_resource]")
{
	const sandbox sb{"listed"};
	sb.write("img/listed.png", png_bytes);
	sb.write("pending/unfinished.png", png_bytes);
	sb.write("img/other.png", png_bytes);

	// Unlisted to begin with...
	sb.list({});
	CHECK(unlisted_resource::resolve(sb.root, "img/listed.png").has_value());

	// ...and refused the moment an entry names it: read fresh, never cached.
	// A pending/ file an entry names is an unfinished upload, not unlisted.
	sb.list({"img/listed.png", "pending/unfinished.png"});
	CHECK_FALSE(unlisted_resource::resolve(sb.root, "img/listed.png").has_value());
	CHECK_FALSE(unlisted_resource::resolve(sb.root, "pending/unfinished.png").has_value());
	CHECK(unlisted_resource::resolve(sb.root, "img/other.png").has_value());

	// A decoded %00 must not truncate "img/listed.png\0x" back to the listed
	// file in the kernel's eyes while the string matches no entry.
	CHECK_FALSE(unlisted_resource::resolve(sb.root, std::string{"img/listed.png\0x", 16}).has_value());

	// A symlink in img/ to a listed file is the listed file.
	std::error_code ec;
	std::filesystem::create_symlink(sb.root / "img" / "listed.png", sb.root / "img" / "alias.png", ec);
	REQUIRE_FALSE(ec);
	CHECK_FALSE(unlisted_resource::resolve(sb.root, "img/alias.png").has_value());
}

TEST_CASE("a manifest that does not parse refuses everything", "[unlisted_resource]")
{
	const sandbox sb{"unparsable"};
	sb.write("img/stray.png", png_bytes);
	sb.write("manifest.json", "{ this is not json");
	CHECK_FALSE(unlisted_resource::resolve(sb.root, "img/stray.png").has_value());

	// With no manifest at all nothing is listed, as the dashboard reads it.
	std::filesystem::remove(sb.root / "manifest.json");
	CHECK(unlisted_resource::resolve(sb.root, "img/stray.png").has_value());
}

TEST_CASE("a path escaping img/ and pending/ is refused", "[unlisted_resource]")
{
	const sandbox sb{"escape"};
	sb.list({});
	sb.write("img/stray.png", png_bytes);
	// The manifest itself sniffs as nothing, so make a second file in the
	// media root that WOULD pass the image check if containment failed.
	sb.write("root.png", png_bytes);

	for(const std::string path: {
	      "../manifest.json",
	      "img/../manifest.json",
	      "img/../root.png",
	      "img/../../outside.png",
	      "pending/../img/stray.png",
	      "root.png",
	      "manifest.json",
	      "//img/stray.png",
	      "img//stray.png",
	      "img/./stray.png",
	      "img\\..\\root.png",
	      "img/",
	      "img",
	      "",
	      "/",
	      "tasks/1.png",
	    })
	{
		INFO("path: " << path);
		CHECK_FALSE(unlisted_resource::resolve(sb.root, path).has_value());
	}

	// Absolute: the server's own path to a real image.
	CHECK_FALSE(unlisted_resource::resolve(sb.root, (sb.root / "img" / "stray.png").string()).has_value());

	// %2e%2e, decoded the way the URL decoder does before pathInfo().
	CHECK_FALSE(unlisted_resource::resolve(sb.root, Wt::Utils::urlDecode("img/%2e%2e/root.png")).has_value());
	CHECK_FALSE(unlisted_resource::resolve(sb.root, Wt::Utils::urlDecode("%2e%2e/outside.png")).has_value());

	// A symlink out of img/ to an image outside the media directory.
	std::error_code ec;
	std::filesystem::create_symlink(sb.base / "outside.png", sb.root / "img" / "escape.png", ec);
	REQUIRE_FALSE(ec);
	CHECK_FALSE(unlisted_resource::resolve(sb.root, "img/escape.png").has_value());

	// A directory is not a file.
	std::filesystem::create_directories(sb.root / "img" / "sub");
	CHECK_FALSE(unlisted_resource::resolve(sb.root, "img/sub").has_value());

	// Still served by its own name, so the refusals above are about the path.
	CHECK(unlisted_resource::resolve(sb.root, "img/stray.png").has_value());
}

TEST_CASE("a missing file, or one that is no image sniff knows, is refused", "[unlisted_resource]")
{
	const sandbox sb{"not-image"};
	sb.list({});
	sb.write("img/.DS_Store", std::string{"\0\0\0\1Bud1", 8});
	// HTML with an SVG inside it, under an SVG's name: not an SVG by its bytes.
	sb.write("img/logo.svg",
	         "<!DOCTYPE html><html><svg xmlns=\"http://www.w3.org/2000/svg\"><script>alert(1)</script>"
	         "</svg></html>");
	sb.write("img/fake.png", "<html>not a png</html>");
	sb.write("img/empty.png", "");

	for(const std::string path: {"img/.DS_Store", "img/logo.svg", "img/fake.png", "img/empty.png", "img/absent.png"})
	{
		INFO("path: " << path);
		CHECK_FALSE(unlisted_resource::resolve(sb.root, path).has_value());
	}
}

TEST_CASE("every response, 404 included, carries no-store, private, nosniff and the CSP", "[unlisted_resource]")
{
	// hardened_headers() takes no outcome, and handleRequest sets it before
	// its first branch, so the 404 carries exactly what a 200 does.
	CHECK(header("Cache-Control") == "no-store, private");
	CHECK(header("X-Content-Type-Options") == "nosniff");
	CHECK(header("Content-Security-Policy") == "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	CHECK(unlisted_resource::hardened_headers().size() == 3);
}

TEST_CASE("a file named with spaces and non-ASCII is served by its encoded URL", "[unlisted_resource]")
{
	const sandbox sb{"encoded"};
	sb.list({});
	std::filesystem::create_directories(sb.root / "img" / "2025 season");
	const std::string relative = "img/2025 season/Ren\xC3\xA9"
	                             "e + team #1?.png";
	sb.write(relative, png_bytes);

	const auto url = admin::unlisted_preview_url(relative);
	// One encoded segment per path component: the slashes stay, and nothing
	// a URL treats specially (space, '+', '#', '?', a non-ASCII byte) does.
	CHECK(url == "/unlisted/img/2025%20season/Ren%C3%A9e%20%2B%20team%20%231%3F.png");
	CHECK(url.starts_with(paths::unlisted_prefix));

	// What the resource sees: the path after the prefix, decoded.
	const auto request_path = Wt::Utils::urlDecode(url.substr(paths::unlisted_prefix.size() - 1));
	CHECK(request_path == "/" + relative);
	auto served = unlisted_resource::resolve(sb.root, request_path);
	REQUIRE(served.has_value());
	CHECK(served->mime == "image/png");
}

namespace
{
	auth::session_data with(auth::capability c, bool logged_in = true)
	{
		auth::session_data s;
		s.logged_in    = logged_in;
		s.user_id      = 9;
		s.capabilities = auth::to_set(c);
		return s;
	}
} // namespace

TEST_CASE("/unlisted/tray is 404 for a visitor and a student without a grant, open to the tray's people",
          "[unlisted_resource]")
{
	CHECK_FALSE(unlisted_resource::tray_authorized(auth::session_data{}));
	CHECK_FALSE(unlisted_resource::tray_authorized(with(auth::capability::upload_photos, false)));
	// A student on the board with no photo grant.
	CHECK_FALSE(unlisted_resource::tray_authorized(with(auth::capability::use_task_board)));
	CHECK(unlisted_resource::tray_authorized(with(auth::capability::upload_photos)));
	CHECK(unlisted_resource::tray_authorized(with(auth::capability::draft_content)));
	CHECK(unlisted_resource::tray_authorized(with(auth::capability::administer_site)));
}

TEST_CASE("/unlisted/img stays administer_site's alone, a drafter included", "[unlisted_resource]")
{
	CHECK_FALSE(unlisted_resource::authorized(with(auth::capability::draft_content)));
	CHECK_FALSE(unlisted_resource::authorized(with(auth::capability::upload_photos)));
	CHECK(unlisted_resource::authorized(with(auth::capability::administer_site)));
}

TEST_CASE("a tray file is served with its sniffed type, a non-image or a path out of tray/ is not",
          "[unlisted_resource]")
{
	sandbox sb{"tray"};
	std::filesystem::create_directories(sb.root / "tray");
	sb.write("tray/2026-12-01-1.png", png_bytes);
	sb.write("tray/notes.txt", "hello");
	sb.write("img/stray.png", png_bytes);

	const auto served = unlisted_resource::resolve_tray(sb.root, "/tray/2026-12-01-1.png");
	REQUIRE(served.has_value());
	CHECK(served->mime == "image/png");
	CHECK(unlisted_resource::resolve_tray(sb.root, "tray/2026-12-01-1.png").has_value());

	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/notes.txt").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/missing.png").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/../img/stray.png").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/..").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/sub/../2026-12-01-1.png").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/a\\b.png").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "img/stray.png").has_value());
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "traysibling/x.png").has_value());
	// And the img/ resolver does not serve tray/.
	CHECK_FALSE(unlisted_resource::resolve(sb.root, "tray/2026-12-01-1.png").has_value());
}

TEST_CASE("a symlink out of tray/ is 404", "[unlisted_resource]")
{
	sandbox sb{"tray-link"};
	std::filesystem::create_directories(sb.root / "tray");
	std::error_code ec;
	std::filesystem::create_symlink(sb.base / "outside.png", sb.root / "tray" / "escape.png", ec);
	REQUIRE_FALSE(ec);
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/escape.png").has_value());
	std::filesystem::create_directory_symlink(sb.base, sb.root / "tray" / "dir", ec);
	CHECK_FALSE(unlisted_resource::resolve_tray(sb.root, "tray/dir/outside.png").has_value());
}

TEST_CASE("the dispatch keeps img/ and pending/ from an uploader or drafter", "[unlisted_resource]")
{
	const auto visitor  = auth::session_data{};
	const auto uploader = with(auth::capability::upload_photos);
	const auto drafter  = with(auth::capability::draft_content);
	const auto coach    = with(auth::capability::administer_site);
	for(const char* tray: {"/tray/a.png", "tray/a.png"})
	{
		CHECK_FALSE(unlisted_resource::request_allowed(visitor, tray));
		CHECK(unlisted_resource::request_allowed(uploader, tray));
		CHECK(unlisted_resource::request_allowed(drafter, tray));
		CHECK(unlisted_resource::request_allowed(coach, tray));
	}
	for(const char* other: {"/img/a.png", "img/a.png", "/pending/a.png", "/other/a.png", "/traysibling/a.png"})
	{
		CHECK_FALSE(unlisted_resource::request_allowed(visitor, other));
		CHECK_FALSE(unlisted_resource::request_allowed(uploader, other));
		CHECK_FALSE(unlisted_resource::request_allowed(drafter, other));
		CHECK(unlisted_resource::request_allowed(coach, other));
	}
}

TEST_CASE("serve answers a path handed over as a temporary, as handleRequest hands it", "[unlisted_resource]")
{
	// request.pathInfo() is a temporary and longer than a short string's
	// buffer; a view kept past the full expression read freed memory and
	// refused every tray file.
	sandbox sb{"serve-temporary"};
	std::filesystem::create_directories(sb.root / "tray");
	sb.write("tray/2026-12-01-1.png", png_bytes);

	auth::session_data uploader;
	uploader.logged_in    = true;
	uploader.capabilities = auth::to_set(auth::capability::upload_photos);
	const auto make_path  = [] { return std::string{"/tray/2026-12-01-1.png"}; };

	const auto served = unlisted_resource::serve(uploader, sb.root, make_path());
	REQUIRE(served.has_value());
	CHECK(served->mime == "image/png");

	// The same path is a 404 for a visitor, and img/ stays out of an uploader's reach.
	CHECK_FALSE(unlisted_resource::serve(auth::session_data{}, sb.root, make_path()).has_value());
	sb.write("img/stray.png", png_bytes);
	CHECK_FALSE(unlisted_resource::serve(uploader, sb.root, std::string{"/img/stray.png"}).has_value());
}
