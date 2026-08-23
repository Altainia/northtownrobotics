#pragma once

#include <Wt/WResource.h>

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Serves task attachments -- member-uploaded files attached to a task,
// stored under <media-dir>/tasks/ (outside git, like all of media/, per
// CLAUDE.md). This is the security boundary in front of those bytes.
//
// Containment (safe_resolve) is the same rule media_resource::safe_resolve
// enforces: canonicalise, then require the resolved path to fall under a
// specific subdirectory, not merely under the root. It is reimplemented
// here rather than called, because media_resource::safe_resolve hard-codes
// "<root>/img" and cannot be repurposed for "<root>/tasks" without editing
// a file this task is not scoped to touch -- see the attachment_resource.cpp
// comment above safe_resolve for the full note.
//
// Content-Type is derived from `kind` (attachment_guard::accepted_attachment
// / task_attachment_record's field: "jpeg" | "png" | an allow-listed
// extension), recovered from the resolved file's own extension -- which is
// what stored_name_for builds from `kind` at store time, never from
// anything client-supplied -- and NEVER by re-parsing the uploader's
// display_name. That direction matters: display_name is attacker-chosen
// text; kind is a value attachment_guard already committed to, by sniffing
// bytes for images or checking a fixed allow-list for everything else. See
// Task 13's review.
class attachment_resource: public Wt::WResource
{
public:
	explicit attachment_resource(std::filesystem::path media_dir);
	~attachment_resource() override;

	// stored_name for a given row id and kind: "<id>.<kind>", e.g. "42.jpeg"
	// or "17.step". Built from the row id and kind only -- never from
	// anything client-supplied, per the brief's containment requirement.
	static std::string stored_name_for(long long id, std::string_view kind);

	// Resolve request_path under <root>/tasks, or nothing if it escapes,
	// names something that is not a regular file there, or is empty.
	static std::optional<std::filesystem::path> safe_resolve(const std::filesystem::path& root,
	                                                          const std::string&           request_path);

	// True for the two image kinds -- these render inline. Everything else
	// downloads; see disposition_for_kind.
	static bool is_image_kind(std::string_view kind);

	// Content-Type for `kind`, never for a filename. Images map to their
	// sniffed format; a handful of document kinds map to a real MIME type
	// so a member's browser offers the right viewer; the CAD formats
	// (step/stl/f3d) and anything else fall back to
	// application/octet-stream. The exact value is moot for anything that
	// also carries Content-Disposition: attachment -- the browser downloads
	// it regardless of what Content-Type claims.
	static std::string mime_for_kind(std::string_view kind);

	// "attachment" for a non-image kind (a .step downloads rather than
	// attempting to render); nullopt for an image (no Content-Disposition
	// header at all, so it renders inline). `filename`, if present, must
	// already have passed sanitize_disposition_filename -- this function
	// does not sanitize.
	static std::optional<std::string> disposition_for_kind(std::string_view                  kind,
	                                                        const std::optional<std::string>& filename);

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
	static std::optional<std::string> sanitize_disposition_filename(std::string_view raw);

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
	std::filesystem::path m_media_dir;
};
