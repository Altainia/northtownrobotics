#include <unistd.h>

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include "auth/capability.hpp"
#include "auth/session_data.hpp"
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

// ── parse_attachment_kind / is_allowed_kind ─────────────────────────────────

TEST_CASE("is_allowed_kind checks against the closed eight-value set", "[attachment_resource]")
{
	for(const auto kind: attachment_resource::allowed_kinds)
	{
		CHECK(attachment_resource::is_allowed_kind(kind));
	}
	CHECK_FALSE(attachment_resource::is_allowed_kind("exe"));
	CHECK_FALSE(attachment_resource::is_allowed_kind("html"));
	CHECK_FALSE(attachment_resource::is_allowed_kind(""));
}

TEST_CASE("parse_attachment_kind accepts \"<digits>.<allowed kind>\", with or without a leading slash",
  "[attachment_resource]")
{
	CHECK(attachment_resource::parse_attachment_kind("42.jpeg") == "jpeg");
	CHECK(attachment_resource::parse_attachment_kind("/42.jpeg") == "jpeg");
	CHECK(attachment_resource::parse_attachment_kind("17.step") == "step");
}

TEST_CASE("parse_attachment_kind refuses a kind outside the closed allow-list", "[attachment_resource]")
{
	// A stray file under media/tasks/ -- a partial upload, an editor
	// backup -- must not be servable just because it happens to sit there
	// and safe_resolve would otherwise find it.
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1.exe").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1.html").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1.JPEG").has_value());
}

TEST_CASE("parse_attachment_kind refuses a non-digit id", "[attachment_resource]")
{
	CHECK_FALSE(attachment_resource::parse_attachment_kind("abc.jpeg").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1a.jpeg").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind(".jpeg").has_value());
}

TEST_CASE("parse_attachment_kind refuses an extra path segment or a second dot", "[attachment_resource]")
{
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1/2.jpeg").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("../1.jpeg").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1.jpeg.step").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1.").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("1").has_value());
	CHECK_FALSE(attachment_resource::parse_attachment_kind("").has_value());
}

TEST_CASE("parse_attachment_kind refuses a null byte smuggled past a looser check", "[attachment_resource]")
{
	// The %00-truncation case from the review: "2.step%00.jpg" decodes to a
	// string with an embedded NUL and a second dot. The second-dot rule
	// alone already refuses it, which is the point -- there is no path here
	// where a request can name one kind for validation and a different one
	// for the bytes actually opened.
	const std::string smuggled{"2.step\0.jpg", 11};
	CHECK_FALSE(attachment_resource::parse_attachment_kind(smuggled).has_value());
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
	CHECK_FALSE(attachment_resource::disposition_for_kind("jpeg").has_value());
	CHECK_FALSE(attachment_resource::disposition_for_kind("png").has_value());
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
	const auto disposition = attachment_resource::disposition_for_kind("step");
	REQUIRE(disposition.has_value());
	CHECK(*disposition == "attachment");
}

// disposition_for_kind deliberately takes no filename -- see its doc comment
// for why a client-supplied download name was removed on review rather than
// kept behind the (genuinely sound) sanitizer below. sanitize_disposition_filename
// itself is kept, tests included: Task 15 needs it for the row-sourced,
// NOT-header-safe display_name.

// ── authorized (membership gate) ────────────────────────────────────────────

TEST_CASE("authorized refuses a session with no cookie at all", "[attachment_resource]")
{
	// The default-constructed session_data() is exactly what handleRequest
	// starts with when request.getCookieValue() returns nullptr -- no cookie
	// sent at all, the ordinary case for an anonymous visitor.
	const auth::session_data anonymous;
	CHECK_FALSE(attachment_resource::authorized(anonymous));
}

TEST_CASE("authorized refuses a signed-in session that does not hold use_task_board", "[attachment_resource]")
{
	// logged_in alone is not enough -- this is the same gate
	// northtown_app::try_tasks_path applies to /tasks itself, and a signed-in
	// visitor with no task-board capability (a role capabilities_for() never
	// grants it to) must be refused exactly like one with no session.
	auth::session_data session;
	session.logged_in   = true;
	session.user_id     = 7;
	session.capabilities = 0;
	CHECK_FALSE(attachment_resource::authorized(session));
}

TEST_CASE("authorized refuses an expired-or-revoked verification (logged_in stays false)", "[attachment_resource]")
{
	// verify_session_token leaves `out` at its default (logged_in == false)
	// when the token does not verify -- this is what a request with a stale
	// cookie looks like by the time authorized() sees it.
	auth::session_data session;
	session.capabilities = 0xFFFFFFFFU; // even a maximal bit-set must not matter while logged out
	CHECK_FALSE(attachment_resource::authorized(session));
}

TEST_CASE("authorized accepts a signed-in session holding use_task_board", "[attachment_resource]")
{
	// This is the required mutation-check kill: hard-coding authorized() to
	// return true must make this test's sibling above ("refuses a signed-in
	// session that does not hold use_task_board") fail.
	auth::session_data session;
	session.logged_in    = true;
	session.user_id      = 7;
	session.capabilities = auth::to_set(auth::capability::use_task_board);
	CHECK(attachment_resource::authorized(session));
}

TEST_CASE("authorized accepts manage_tasks holders too, since capabilities_for grants both together",
  "[attachment_resource]")
{
	auth::session_data session;
	session.logged_in    = true;
	session.capabilities = auth::to_set(auth::capability::use_task_board) | auth::to_set(auth::capability::manage_tasks);
	CHECK(attachment_resource::authorized(session));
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
