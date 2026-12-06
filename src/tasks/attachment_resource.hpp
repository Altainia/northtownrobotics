#pragma once

#include <Wt/WResource.h>

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "auth/session_data.hpp"

// Serves task attachments -- member-uploaded files attached to a task,
// stored under <media-dir>/tasks/ (outside git, like all of media/, per
// CLAUDE.md). This is the security boundary in front of those bytes: NOT
// only containment, but membership. The design spec describes a task
// attachment as living "behind the members gate," unlike a manifest image
// which "goes to the open web" -- so, unlike media_resource, this resource
// must refuse a request that carries no valid session holding
// use_task_board, not merely one that names a bad path. See `authorized`.
//
// Containment (safe_resolve) is media::resolve_within against "<root>/tasks",
// the same rule media_resource::safe_resolve applies to "<root>/img":
// canonicalise, then require the resolved path to fall under that
// subdirectory, not merely under the root.
//
// Content-Type is derived from `kind` (attachment_guard::accepted_attachment
// / task_attachment_record's field: "jpeg" | "png" | an allow-listed
// extension), parsed and validated from the REQUEST PATH itself against a
// closed allow-list (see parse_attachment_kind) -- never inferred from
// whatever extension the resolved file happens to carry, and never by
// re-parsing the uploader's display_name. That direction matters:
// display_name is attacker-chosen text; kind is a value attachment_guard
// already committed to, by sniffing bytes for images or checking a fixed
// allow-list for everything else. See Task 13's review.
class attachment_resource: public Wt::WResource
{
public:
	explicit attachment_resource(std::filesystem::path media_dir, std::string db_path);
	~attachment_resource() override;

	// stored_name for a given row id and kind: "<id>.<kind>", e.g. "42.jpeg"
	// or "17.step". Built from the row id and kind only -- never from
	// anything client-supplied, per the brief's containment requirement.
	static std::string stored_name_for(long long id, std::string_view kind);

	// The closed set of `kind` values this store can ever hold, because
	// nothing writes anything else into it: the four image kinds
	// attachment_guard sniffs (the site's own: JPEG, PNG, WebP, SVG), plus
	// its document allow-list.
	static constexpr std::array<std::string_view, 10> allowed_kinds{
	  "jpeg", "png", "webp", "svg", "pdf", "csv", "txt", "step", "stl", "f3d",
	};

	static bool is_allowed_kind(std::string_view kind);

	// Parses "<positive-integer>.<kind>" from a request path -- one leading
	// '/' tolerated, kind checked against allowed_kinds -- and returns kind
	// on success. Anything else is refused here, before the path ever
	// reaches safe_resolve: an extra path segment, a missing or a second
	// dot, a non-digit id, an id-only or kind-only string, an unknown kind,
	// or anything a decoded '\0' or similar could smuggle past a looser
	// check. This is what stops safe_resolve from being asked to serve a
	// stray file under media/tasks/ (a partial upload, an editor backup)
	// that happens to resolve and exist but was never given a `kind` by
	// anything in this codebase.
	static std::optional<std::string> parse_attachment_kind(const std::string& request_path);

	// Resolve request_path under <root>/tasks, or nothing if it escapes,
	// names something that is not a regular file there, or is empty.
	static std::optional<std::filesystem::path> safe_resolve(const std::filesystem::path& root,
	                                                          const std::string&           request_path);

	// True for the image kinds (tasks::is_image_attachment_kind) -- these
	// render inline. Everything else downloads; see disposition_for_kind. An
	// SVG renders inline too, and is inert for the reason every media
	// response's SVG is: hardened_headers' CSP (no script, a sandboxed
	// unique origin) on every response, the one /asset/ and /unlisted/ send.
	static bool is_image_kind(std::string_view kind);

	// Content-Type for `kind`, never for a filename. Images map to their
	// sniffed format; a handful of document kinds map to a real MIME type
	// so a member's browser offers the right viewer; the CAD formats
	// (step/stl/f3d) fall back to application/octet-stream, since no
	// browser-meaningful MIME type exists for them. The exact value is moot
	// for anything that also carries Content-Disposition: attachment -- the
	// browser downloads it regardless of what Content-Type claims. `kind`
	// reaching this function has already passed is_allowed_kind in
	// handleRequest (via parse_attachment_kind), so the fallback below is
	// unreachable in practice and exists only as a defensive default.
	static std::string mime_for_kind(std::string_view kind);

	// "attachment" for a non-image kind (a .step downloads rather than
	// attempting to render); nullopt for an image (no Content-Disposition
	// header at all, so it renders inline).
	//
	// Deliberately takes no filename: an earlier draft accepted an optional,
	// sanitized client-supplied name for the download via a query parameter.
	// Removed on review -- not because the sanitizer was unsafe (it wasn't),
	// but because a client-chosen filename on a trusted domain is a
	// spoofing primitive regardless of how clean the string is
	// (/attachment/2.step?name=setup.bat), Caddy's file_server ignores
	// query strings in production so it did nothing there anyway, and
	// Task 15 has the real, row-sourced display_name for this job.
	static std::optional<std::string> disposition_for_kind(std::string_view kind);

	// The quoted-string form of a Content-Disposition filename parameter is
	// broken by a literal '"' or '\', and any control character -- CR/LF
	// most importantly -- injects a second header line if placed there
	// unsanitized (attachment_guard's base-name reduction strips path
	// separators only; it does not touch these). This keeps printable ASCII
	// other than '"' and '\' verbatim, drops every control character
	// (CR/LF included) rather than substituting something that could itself
	// be structurally significant, and replaces non-ASCII bytes with '_'
	// rather than attempting RFC 5987 filename* encoding, which this
	// suggested-name-only feature does not need. An input that is empty, or
	// becomes empty after sanitization, comes back as nullopt: no filename
	// parameter at all beats a fabricated one.
	//
	// True when session may reach this resource at all: a live, unexpired
	// token (verified against the database in handleRequest) belonging to a
	// user whose role currently holds use_task_board -- the same capability
	// northtown_app::try_tasks_path requires of /tasks itself. A false
	// result gets the EXACT SAME response an unresolved id gets in
	// handleRequest: the site's ordinary 404, never a 403 and never a
	// sign-in redirect. Either of those would disclose that a valid id
	// exists behind the gate -- the same rule try_tasks_path's own comment
	// records for /tasks, and the reason this function returns a bare bool
	// rather than a reason code a caller might be tempted to surface.
	static bool authorized(const auth::session_data& session);

	// The two headers set on EVERY response from this resource, refusals
	// included -- identical to media_resource's hardened CSP and nosniff,
	// for the same reason: the store holds member-uploaded bytes and a
	// document opened at a URL must be inert.
	//
	// Exposed as pure data, taking no request or outcome, because
	// Wt::Http::Response cannot be constructed outside Wt itself in 4.13.1
	// (private constructor, friended only to Wt::WResource and
	// Wt::WebSession) -- the same wall docs/known-issues.md's media
	// CSP/nosniff note records for media_resource -- so handleRequest's
	// actual behaviour is not directly unit-testable here either.
	// handleRequest calls this once, unconditionally, before any branch
	// that could 404 or refuse, so "every response carries these" is a
	// structural guarantee this function's own signature enforces: it
	// cannot see the outcome, so it cannot vary by it.
	static std::vector<std::pair<std::string, std::string>> hardened_headers();

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	// The site's ordinary 404, byte-identical every time it is written --
	// that sameness is the security property that matters (see
	// handleRequest's comment on refusing an unauthorized request exactly
	// like an unresolved one, never a 403 or a sign-in prompt that would
	// disclose which one it was). handleRequest used to write these four
	// lines out separately at each of its four refusal points; factoring
	// them into one function is what makes "all four are byte-identical"
	// visible to a reader instead of merely true by luck.
	static void refuse(Wt::Http::Response& response);

	std::filesystem::path m_media_dir;
	std::string           m_db_path;
};
