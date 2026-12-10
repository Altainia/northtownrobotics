#include <unistd.h>

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "media/media_resource.hpp"

namespace
{
	// One directory per test case, never one shared between them.
	//
	// This was a fixed `temp_directory_path()/"ntr-media-resource"` that every
	// case remove_all()'d on entry. Catch2 registers each TEST_CASE separately
	// and `ctest -j` runs them concurrently, so the ten cases below raced on
	// that one directory: one case deleted the tree another was midway through
	// resolving, and the suite failed with a media assertion (reproduced 2 runs
	// in 20). It presents as a real regression in whatever the reader happens to
	// be working on, which is the expensive part — this cost a reviewer of the
	// admin CMS branch real time chasing a failure that branch had not caused.
	//
	// The caller's `name` is what separates them. The pid alone would not,
	// because these cases share a process.
	//
	// `base` exists as well as `root` because two cases below need a file
	// OUTSIDE the root that the resource must never reach — and
	// `temp_directory_path()` itself is the shared thing being escaped here.
	// "One level above the root" is now this case's own base directory.
	struct sandbox
	{
		std::filesystem::path base;
		std::filesystem::path root;

		explicit sandbox(const std::string& name):
		  base{std::filesystem::temp_directory_path() /
		       ("ntr-media-resource-" + std::to_string(::getpid()) + "-" + name)},
		  root{base / "root"}
		{
			std::filesystem::remove_all(base);
			std::filesystem::create_directories(root / "img");
			std::ofstream{root / "img" / "logo.png"} << "fake-png";

			// A file the resource must never reach, one level above the root.
			std::ofstream{base / "ntr-secret.txt"} << "secret";
		}

		~sandbox()
		{
			std::error_code ec;
			std::filesystem::remove_all(base, ec);
		}

		sandbox(const sandbox&)            = delete;
		sandbox& operator=(const sandbox&) = delete;
	};
} // namespace

TEST_CASE("a path inside the root resolves")
{
	const sandbox sb{"inside"};
	const auto    resolved = media_resource::safe_resolve(sb.root, "img/logo.png");
	REQUIRE(resolved.has_value());
	REQUIRE(resolved->filename() == "logo.png");
}

TEST_CASE("traversal outside the root is refused")
{
	const sandbox sb{"traversal"};
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "../ntr-secret.txt").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "img/../../ntr-secret.txt").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "/etc/passwd").has_value());
}

TEST_CASE("a missing file inside the root is refused")
{
	const sandbox sb{"missing"};
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "img/absent.png").has_value());
}

TEST_CASE("an empty path is refused")
{
	const sandbox sb{"empty"};
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "").has_value());
}

TEST_CASE("a symlink pointing out of the root is refused")
{
	// weakly_canonical resolves symlinks before the containment check, which is
	// exactly why the check must come after canonicalisation. A manifest that
	// named a symlink would otherwise hand out any file on the host.
	const sandbox sb{"symlink"};
	// This case's own base directory, not the shared temp root: what matters is
	// that the target sits outside `root`, and `base` does.
	const auto outside = sb.base / "ntr-secret.txt";

	std::error_code ec;
	std::filesystem::create_symlink(outside, sb.root / "img" / "escape.png", ec);
	if(ec)
	{
		SUCCEED("symlinks unsupported on this filesystem");
		return;
	}

	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "img/escape.png").has_value());
}

TEST_CASE("a sibling directory whose name merely starts with the root's is refused")
{
	// The containment check requires a path separator at the boundary. Without
	// it a naive prefix test would accept "/srv/media-private" for root
	// "/srv/media" — a real class of bug, not a hypothetical.
	const sandbox sb{"sibling"};
	const auto    sibling = sb.root.parent_path() / (sb.root.filename().string() + "-private");
	std::filesystem::create_directories(sibling);
	std::ofstream{sibling / "creds.txt"} << "creds";

	// Derived from the sibling actually created rather than spelled out: the
	// directory is per-case now, and a literal would silently stop naming it.
	REQUIRE_FALSE(
	  media_resource::safe_resolve(sb.root, "../" + sibling.filename().string() + "/creds.txt").has_value());
}

TEST_CASE("a path resolving to the root itself, or to a directory, is refused")
{
	const sandbox sb{"directory"};
	std::filesystem::create_directories(sb.root / "subdir");

	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, ".").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "img/..").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "subdir").has_value());
}

TEST_CASE("an absolute path inside the root still resolves")
{
	// Leading slashes are stripped before joining, so "/img/logo.png" is the
	// same request as "img/logo.png" — this is what a browser actually sends.
	const sandbox sb{"absolute"};
	REQUIRE(media_resource::safe_resolve(sb.root, "/img/logo.png").has_value());
	REQUIRE(media_resource::safe_resolve(sb.root, "img//logo.png").has_value());
}

TEST_CASE("the manifest is unreachable through the media resource")
{
	// The manifest holds tier-2 person data — staff contacts, alumni entries,
	// photo captions — and must never be servable at a URL. Assets are served
	// from <root>/img/ only; the manifest deliberately sits in root itself,
	// outside that boundary.
	const sandbox sb{"manifest"};
	std::ofstream{sb.root / "manifest.json"} << R"({"staff":[{"name":"Jane Mentor","email":"jane@example.org"}]})";

	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "manifest.json").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "../manifest.json").has_value());
	// Cancels back out to root/manifest.json — the escape this guards against.
	REQUIRE_FALSE(media_resource::safe_resolve(sb.root, "img/../manifest.json").has_value());
}

TEST_CASE("mime_for is case-insensitive on the extension")
{
	// Phones commonly emit "IMG_1234.JPG"; without this the browser gets
	// application/octet-stream and refuses to render the image inline.
	REQUIRE(media_resource::mime_for("photo.JPG") == "image/jpeg");
	REQUIRE(media_resource::mime_for("photo.jpg") == "image/jpeg");
	REQUIRE(media_resource::mime_for("photo.PNG") == "image/png");
	REQUIRE(media_resource::mime_for("photo.WeBp") == "image/webp");
	REQUIRE(media_resource::mime_for("photo.svg") == "image/svg+xml");
	REQUIRE(media_resource::mime_for("photo.unknown") == "application/octet-stream");
}

// No test case here drives handleRequest() to check the Content-Security-Policy
// and X-Content-Type-Options headers it now sets on every response (see
// media_resource.cpp). That is deliberate, not an oversight: Wt::Http::Response
// in 4.13.1 has addHeader()/insertHeader() but no reader, and its constructors
// are `private`, friended only to `Wt::WResource` and `Wt::WebSession` — not to
// subclasses — so nothing outside Wt itself can even construct one to hand to
// handleRequest(). Confirmed by trying: `Wt::Http::Response r{...}` from a
// standalone translation unit fails with "is private within this context" on
// the two-argument constructor, and there is no accessor to read a header back
// even when a Response does exist. Wt::Test::WTestEnvironment does not help
// either — it fakes *incoming* request state for widget tests, not outgoing
// resource headers. So this header pair is pinned only at the e2e layer, not
// here. See docs/known-issues.md ("CUTOVER BLOCKER: the media CSP/nosniff
// headers...") for the full note, including why both media_resource.cpp and
// the Caddyfile must be kept in step by hand.
