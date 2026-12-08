#pragma once

#include <Wt/WResource.h>

#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "auth/session_data.hpp"

// /document/<id>: a team document's download (spec
// 2026-12-07-team-documents-design.md). A mounted resource, like
// /attachment/, under its own first segment: one mounted under /documents/
// would stop Wt's httpd handing a bare /documents (the page) to the app, the
// /attendance trap.
//
// On EVERY request, before anything is served:
//   1. The session is read from the session cookie through
//      auth::read_only_session_lookup, as attachment_resource reads it, and
//      the row is read fresh (document_db's read-only lookup), so a role
//      removed from the document's set, or a member's role changed, takes
//      effect at the very next request.
//   2. documents::may_open(session, row.roles): signed in, and holding
//      administer_site or a role in the set.
//   3. The file is media/documents/<id>.<kind>, built from the row and
//      contained by media::resolve_within, and must be a regular file.
// Anything else (signed out, a role not in the set, a path that is not
// digits, a missing row, a missing file) is the same 404, byte for byte,
// never a 403 or a sign-in prompt: either would say a document is there.
//
// Every response, refusals included, carries media::private_file_headers()
// (the media CSP, nosniff, no-store, private). Every success is
// Content-Disposition: attachment, whatever the kind: documents are stored as
// uploaded, an SVG uncleaned, so nothing here is ever rendered inline.
//
// In production this MUST reach the app through Caddy's reverse_proxy and
// never be file-served, exactly as /attachment/: a file_server rule would
// skip every check above (Caddyfile, docs/known-issues.md).
class document_resource: public Wt::WResource
{
public:
	document_resource(std::filesystem::path media_dir, std::string db_path);
	~document_resource() override;

	// A positive id, digits only, no leading zero, with or without one leading
	// '/' ("/12", "12"). Anything else ("", "/0", "/-1", "/12/x", "/12.pdf",
	// "/1e3", a decoded "%00", one too large for a long long) is nullopt.
	static std::optional<long long> parse_document_id(const std::string& request_path);

	// `attachment; filename="<fallback>"; filename*=UTF-8''<encoded>`: the
	// fallback is media::disposition_fallback_name (the one rule, shared),
	// "document.<kind>" when that leaves nothing; the encoded form keeps the
	// real name (or that default, for an empty one). One header line, always.
	static std::string disposition_for(std::string_view display_name, std::string_view kind);

	// Everything a response is: handleRequest writes this out and decides
	// nothing. A refusal has `body` and no file; a success has the file, open
	// at its first byte.
	struct reply
	{
		int                                              status{404};
		std::string                                      mime;
		std::vector<std::pair<std::string, std::string>> headers;
		std::string                                      body;
		std::optional<std::ifstream>                     file;
	};

	// The whole decision after the cookie: `session` is what the cookie
	// verified to (a default session_data when there was none or it did not
	// verify), `request_path` the decoded path after the prefix.
	static reply answer(const auth::session_data& session, const std::filesystem::path& media_dir,
	                    const std::string& db_path, const std::string& request_path);

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	std::filesystem::path m_media_dir;
	std::string           m_db_path;
};
