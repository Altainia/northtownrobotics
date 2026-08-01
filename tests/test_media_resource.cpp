#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>

#include "media/media_resource.hpp"

namespace
{
	std::filesystem::path make_root()
	{
		const auto root = std::filesystem::temp_directory_path() / "ntr-media-resource";
		std::filesystem::remove_all(root);
		std::filesystem::create_directories(root / "img");
		std::ofstream{root / "img" / "logo.png"} << "fake-png";

		// A file the resource must never reach, one level above the root.
		std::ofstream{std::filesystem::temp_directory_path() / "ntr-secret.txt"} << "secret";
		return root;
	}
} // namespace

TEST_CASE("a path inside the root resolves")
{
	const auto root     = make_root();
	const auto resolved = media_resource::safe_resolve(root, "img/logo.png");
	REQUIRE(resolved.has_value());
	REQUIRE(resolved->filename() == "logo.png");
}

TEST_CASE("traversal outside the root is refused")
{
	const auto root = make_root();
	REQUIRE_FALSE(media_resource::safe_resolve(root, "../ntr-secret.txt").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/../../ntr-secret.txt").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "/etc/passwd").has_value());
}

TEST_CASE("a missing file inside the root is refused")
{
	const auto root = make_root();
	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/absent.png").has_value());
}

TEST_CASE("an empty path is refused")
{
	const auto root = make_root();
	REQUIRE_FALSE(media_resource::safe_resolve(root, "").has_value());
}

TEST_CASE("a symlink pointing out of the root is refused")
{
	// weakly_canonical resolves symlinks before the containment check, which is
	// exactly why the check must come after canonicalisation. A manifest that
	// named a symlink would otherwise hand out any file on the host.
	const auto root    = make_root();
	const auto outside = std::filesystem::temp_directory_path() / "ntr-secret.txt";

	std::error_code ec;
	std::filesystem::create_symlink(outside, root / "img" / "escape.png", ec);
	if(ec)
	{
		SUCCEED("symlinks unsupported on this filesystem");
		return;
	}

	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/escape.png").has_value());
}

TEST_CASE("a sibling directory whose name merely starts with the root's is refused")
{
	// The containment check requires a path separator at the boundary. Without
	// it a naive prefix test would accept "/srv/media-private" for root
	// "/srv/media" — a real class of bug, not a hypothetical.
	const auto root    = make_root();
	const auto sibling = root.parent_path() / (root.filename().string() + "-private");
	std::filesystem::create_directories(sibling);
	std::ofstream{sibling / "creds.txt"} << "creds";

	REQUIRE_FALSE(media_resource::safe_resolve(root, "../ntr-media-resource-private/creds.txt").has_value());
}

TEST_CASE("a path resolving to the root itself, or to a directory, is refused")
{
	const auto root = make_root();
	std::filesystem::create_directories(root / "subdir");

	REQUIRE_FALSE(media_resource::safe_resolve(root, ".").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/..").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "subdir").has_value());
}

TEST_CASE("an absolute path inside the root still resolves")
{
	// Leading slashes are stripped before joining, so "/img/logo.png" is the
	// same request as "img/logo.png" — this is what a browser actually sends.
	const auto root = make_root();
	REQUIRE(media_resource::safe_resolve(root, "/img/logo.png").has_value());
	REQUIRE(media_resource::safe_resolve(root, "img//logo.png").has_value());
}

TEST_CASE("the manifest is unreachable through the media resource")
{
	// The manifest holds tier-2 person data — staff contacts, alumni entries,
	// photo captions — and must never be servable at a URL. Assets are served
	// from <root>/img/ only; the manifest deliberately sits in root itself,
	// outside that boundary.
	const auto root = make_root();
	std::ofstream{root / "manifest.json"} << R"({"staff":[{"name":"Jane Mentor","email":"jane@example.org"}]})";

	REQUIRE_FALSE(media_resource::safe_resolve(root, "manifest.json").has_value());
	REQUIRE_FALSE(media_resource::safe_resolve(root, "../manifest.json").has_value());
	// Cancels back out to root/manifest.json — the escape this guards against.
	REQUIRE_FALSE(media_resource::safe_resolve(root, "img/../manifest.json").has_value());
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
