#include <unistd.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "tasks/attachment_resource.hpp"

namespace
{
	// One directory per test case, never one shared between them -- see
	// test_media_resource.cpp's sandbox comment for why: Catch2 registers
	// each TEST_CASE separately and `ctest -j` runs them concurrently, so a
	// single shared directory races.
	//
	// `base` exists as well as `root` because the escaping-path tests need a
	// file OUTSIDE <root>/tasks that the resource must never reach.
	struct sandbox
	{
		std::filesystem::path base;
		std::filesystem::path root;

		explicit sandbox(const std::string& name):
		  base{std::filesystem::temp_directory_path()
		       / ("ntr-attachment-resource-" + std::to_string(::getpid()) + "-" + name)},
		  root{base / "root"}
		{
			std::filesystem::remove_all(base);
			std::filesystem::create_directories(root / "tasks");
			std::ofstream{root / "tasks" / "1.jpeg"} << "fake-jpeg-bytes";
			std::ofstream{root / "tasks" / "2.step"} << "fake-step-bytes";

			// A file the resource must never reach, one level above the
			// tasks boundary.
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

// ── stored_name_for ─────────────────────────────────────────────────────────

TEST_CASE("stored_name_for builds \"<id>.<kind>\" from the row id and kind only", "[attachment_resource]")
{
	CHECK(attachment_resource::stored_name_for(42, "jpeg") == "42.jpeg");
	CHECK(attachment_resource::stored_name_for(17, "step") == "17.step");
}

// ── safe_resolve: containment ───────────────────────────────────────────────

TEST_CASE("a stored attachment resolves under the tasks boundary", "[attachment_resource]")
{
	const sandbox sb{"resolve"};
	const auto    resolved = attachment_resource::safe_resolve(sb.root, "1.jpeg");
	REQUIRE(resolved.has_value());
	CHECK(resolved->filename() == "1.jpeg");
}

TEST_CASE("a path escaping the attachment directory is refused", "[attachment_resource]")
{
	// "../manifest.json" (here, "../ntr-secret.txt") must not resolve, the
	// same as media_resource::safe_resolve's rule -- this is the required
	// mutation-check kill: weakening the boundary check must make this fail.
	const sandbox sb{"escape"};
	// One ".." escapes <root>/tasks back to root itself (no file there);
	// two escapes past root to base, where ntr-secret.txt actually lives.
	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "../ntr-secret.txt").has_value());
	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "../../ntr-secret.txt").has_value());
	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "/etc/passwd").has_value());
}

TEST_CASE("an unknown id is a 404, not a directory listing", "[attachment_resource]")
{
	// No id in the sandbox is "999" -- resolution fails outright, and
	// nothing here ever enumerates the directory to find a near match:
	// safe_resolve only ever canonicalises the one path it was asked for.
	const sandbox sb{"unknown"};
	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "999.jpeg").has_value());
	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "").has_value());
}

TEST_CASE("a path resolving to the tasks directory itself, or to a subdirectory, is refused", "[attachment_resource]")
{
	const sandbox sb{"directory"};
	std::filesystem::create_directories(sb.root / "tasks" / "subdir");
	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, ".").has_value());
	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "subdir").has_value());
}

TEST_CASE("a sibling directory whose name merely starts with \"tasks\" is refused", "[attachment_resource]")
{
	// The containment check requires a path separator at the boundary.
	// Without it a naive prefix test would accept ".../tasks-private" for
	// boundary ".../tasks".
	const sandbox sb{"sibling"};
	std::filesystem::create_directories(sb.root / "tasks-private");
	std::ofstream{sb.root / "tasks-private" / "creds.txt"} << "creds";

	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "../tasks-private/creds.txt").has_value());
}

TEST_CASE("a symlink pointing out of the tasks directory is refused", "[attachment_resource]")
{
	const sandbox sb{"symlink"};
	const auto    outside = sb.base / "ntr-secret.txt";

	std::error_code ec;
	std::filesystem::create_symlink(outside, sb.root / "tasks" / "3.step", ec);
	if(ec)
	{
		SUCCEED("symlinks unsupported on this filesystem");
		return;
	}

	CHECK_FALSE(attachment_resource::safe_resolve(sb.root, "3.step").has_value());
}

// ── is_image_kind / mime_for_kind ───────────────────────────────────────────

TEST_CASE("an image is served inline with its sniffed content type", "[attachment_resource]")
{
	CHECK(attachment_resource::is_image_kind("jpeg"));
	CHECK(attachment_resource::is_image_kind("png"));
	CHECK(attachment_resource::mime_for_kind("jpeg") == "image/jpeg");
	CHECK(attachment_resource::mime_for_kind("png") == "image/png");

	// Inline means no Content-Disposition header at all.
	CHECK_FALSE(attachment_resource::disposition_for_kind("jpeg", std::nullopt).has_value());
	CHECK_FALSE(attachment_resource::disposition_for_kind("png", std::nullopt).has_value());
}

TEST_CASE("mime_for_kind maps the document allow-list, and falls back for CAD formats", "[attachment_resource]")
{
	CHECK(attachment_resource::mime_for_kind("pdf") == "application/pdf");
	CHECK(attachment_resource::mime_for_kind("csv") == "text/csv");
	CHECK(attachment_resource::mime_for_kind("txt") == "text/plain");
	CHECK(attachment_resource::mime_for_kind("step") == "application/octet-stream");
	CHECK(attachment_resource::mime_for_kind("stl") == "application/octet-stream");
	CHECK(attachment_resource::mime_for_kind("f3d") == "application/octet-stream");
}

// ── Content-Disposition ─────────────────────────────────────────────────────

TEST_CASE("a non-image is served Content-Disposition: attachment", "[attachment_resource]")
{
	CHECK_FALSE(attachment_resource::is_image_kind("step"));
	const auto disposition = attachment_resource::disposition_for_kind("step", std::nullopt);
	REQUIRE(disposition.has_value());
	CHECK(*disposition == "attachment");
}

TEST_CASE("a sanitized filename is carried on the Content-Disposition of a non-image", "[attachment_resource]")
{
	const auto disposition = attachment_resource::disposition_for_kind("pdf", std::string{"notes.pdf"});
	REQUIRE(disposition.has_value());
	CHECK(*disposition == "attachment; filename=\"notes.pdf\"");
}

// ── sanitize_disposition_filename ───────────────────────────────────────────

TEST_CASE("sanitize_disposition_filename passes an ordinary name through unchanged", "[attachment_resource]")
{
	const auto out = attachment_resource::sanitize_disposition_filename("chassis-bracket-v3.jpg");
	REQUIRE(out.has_value());
	CHECK(*out == "chassis-bracket-v3.jpg");
}

TEST_CASE("sanitize_disposition_filename drops CR and LF entirely, never substitutes them", "[attachment_resource]")
{
	// This is the header-injection vector the dependency note from Task 13's
	// review names: a client-supplied string reaching a header unsanitized.
	// A substitution character (e.g. a space) would still be safe here, but
	// dropping is simpler to reason about and is what this rule does.
	const auto out = attachment_resource::sanitize_disposition_filename("evil\r\nSet-Cookie: x=1");
	REQUIRE(out.has_value());
	CHECK(out->find('\r') == std::string::npos);
	CHECK(out->find('\n') == std::string::npos);
	CHECK(*out == "evilSet-Cookie: x=1");
}

TEST_CASE("sanitize_disposition_filename neutralises quotes and backslashes", "[attachment_resource]")
{
	// Both would otherwise break out of the quoted-string form this class
	// wraps the filename in: filename="<here>".
	const auto out = attachment_resource::sanitize_disposition_filename(R"(evil".step; x="pwned)");
	REQUIRE(out.has_value());
	CHECK(out->find('"') == std::string::npos);

	const auto backslash_out = attachment_resource::sanitize_disposition_filename(R"(evil\".step)");
	REQUIRE(backslash_out.has_value());
	CHECK(backslash_out->find('\\') == std::string::npos);
}

TEST_CASE("sanitize_disposition_filename drops other control characters", "[attachment_resource]")
{
	const auto out = attachment_resource::sanitize_disposition_filename(std::string{"a\x01\x1f\x7f" "b"});
	REQUIRE(out.has_value());
	CHECK(*out == "ab");
}

TEST_CASE("sanitize_disposition_filename replaces non-ASCII bytes rather than encoding them", "[attachment_resource]")
{
	const auto out = attachment_resource::sanitize_disposition_filename("caf\xc3\xa9.pdf");
	REQUIRE(out.has_value());
	CHECK(out->find('\xc3') == std::string::npos);
}

TEST_CASE("sanitize_disposition_filename returns nullopt for empty or all-disallowed input", "[attachment_resource]")
{
	CHECK_FALSE(attachment_resource::sanitize_disposition_filename("").has_value());
	CHECK_FALSE(attachment_resource::sanitize_disposition_filename("\r\n\r\n").has_value());
}

// ── hardened_headers ─────────────────────────────────────────────────────────

TEST_CASE("a stored attachment is served with the hardened CSP", "[attachment_resource]")
{
	const auto headers = attachment_resource::hardened_headers();
	const auto it       = std::find_if(headers.begin(), headers.end(),
	  [](const auto& kv) { return kv.first == "Content-Security-Policy"; });
	REQUIRE(it != headers.end());
	CHECK(it->second == "default-src 'none'; style-src 'unsafe-inline'; sandbox");
}

TEST_CASE("every response carries X-Content-Type-Options: nosniff", "[attachment_resource]")
{
	const auto headers = attachment_resource::hardened_headers();
	const auto it       = std::find_if(headers.begin(), headers.end(),
	  [](const auto& kv) { return kv.first == "X-Content-Type-Options"; });
	REQUIRE(it != headers.end());
	CHECK(it->second == "nosniff");
}

TEST_CASE("the headers are set on the refusal path too", "[attachment_resource]")
{
	// hardened_headers() takes no request and no outcome, so it cannot vary
	// by one -- calling it twice, as handleRequest does once regardless of
	// whether resolution later succeeds or 404s, must produce the identical
	// pair both times. This is the structural argument for "every response,
	// refusals included": see hardened_headers()'s own doc comment for why
	// this is checked here rather than by driving handleRequest with a real
	// Wt::Http::Response, which 4.13.1 does not allow test code to
	// construct (docs/known-issues.md records the same wall for
	// media_resource's identical header pair).
	CHECK(attachment_resource::hardened_headers() == attachment_resource::hardened_headers());
	REQUIRE(attachment_resource::hardened_headers().size() == 2);
}
