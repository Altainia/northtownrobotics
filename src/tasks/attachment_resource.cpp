#include "attachment_resource.hpp"

#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <algorithm>
#include <cctype>
#include <fstream>
#include <utility>

#include "auth/capability.hpp"
#include "auth/session_cookie.hpp"
#include "auth/user_db.hpp"

attachment_resource::attachment_resource(std::filesystem::path media_dir, std::string db_path):
  m_media_dir{std::move(media_dir)}, m_db_path{std::move(db_path)}
{
}

attachment_resource::~attachment_resource()
{
	beingDeleted();
}

std::string attachment_resource::stored_name_for(long long id, std::string_view kind)
{
	return std::to_string(id) + "." + std::string(kind);
}

bool attachment_resource::is_allowed_kind(std::string_view kind)
{
	return std::find(allowed_kinds.begin(), allowed_kinds.end(), kind) != allowed_kinds.end();
}

std::optional<std::string> attachment_resource::parse_attachment_kind(const std::string& request_path)
{
	std::string_view sv{request_path};
	if(!sv.empty() && sv.front() == '/')
	{
		sv.remove_prefix(1);
	}
	if(sv.empty())
	{
		return std::nullopt;
	}

	// Exactly one segment: no further path separators, decoded or otherwise.
	if(sv.find('/') != std::string_view::npos || sv.find('\\') != std::string_view::npos)
	{
		return std::nullopt;
	}

	const auto dot = sv.find('.');
	if(dot == std::string_view::npos || dot == 0 || dot == sv.size() - 1)
	{
		return std::nullopt;
	}
	// Exactly one dot: "1.jpeg.step" and "1." must not sneak through, and
	// neither should a stray embedded byte that decoded into something
	// dot-shaped.
	if(sv.find('.', dot + 1) != std::string_view::npos)
	{
		return std::nullopt;
	}

	const auto id_part = sv.substr(0, dot);
	if(!std::all_of(id_part.begin(), id_part.end(), [](unsigned char c) { return std::isdigit(c) != 0; }))
	{
		return std::nullopt;
	}

	const std::string kind{sv.substr(dot + 1)};
	if(!is_allowed_kind(kind))
	{
		return std::nullopt;
	}
	return kind;
}

// media_resource::safe_resolve is the model for this containment rule, and
// this is a deliberate reimplementation of its technique rather than a
// call to it: that function hard-codes its served boundary as "<root>/img"
// (canonical_root / "img", literally, in media_resource.cpp), so it cannot
// be pointed at "<root>/tasks" without editing media_resource itself --
// which this task's brief does not include in its file list. Reported
// rather than silently duplicated: the containment *rule* (canonicalise
// both sides, then require a path-separator-bounded prefix match against a
// specific subdirectory of root, not root itself) is copied exactly; only
// the fixed subdirectory name differs.
std::optional<std::filesystem::path> attachment_resource::safe_resolve(const std::filesystem::path& root,
                                                                       const std::string&           request_path)
{
	if(request_path.empty())
	{
		return std::nullopt;
	}

	std::error_code ec;
	const auto      canonical_root = std::filesystem::weakly_canonical(root, ec);
	if(ec)
	{
		return std::nullopt;
	}

	// The served boundary is <root>/tasks, not <root> itself -- see the
	// comment above.
	const auto served_root = std::filesystem::weakly_canonical(canonical_root / "tasks", ec);
	if(ec)
	{
		return std::nullopt;
	}

	// An absolute request path would make operator/ discard the root entirely.
	std::string relative = request_path;
	while(!relative.empty() && relative.front() == '/')
	{
		relative.erase(relative.begin());
	}
	if(relative.empty())
	{
		return std::nullopt;
	}

	const auto candidate = std::filesystem::weakly_canonical(canonical_root / "tasks" / relative, ec);
	if(ec)
	{
		return std::nullopt;
	}

	// Containment check after canonicalisation, so "tasks/../../x" is
	// caught, with a path-separator boundary so a sibling directory that
	// merely starts with the same characters (e.g. "tasks-private") cannot
	// satisfy a naive prefix test.
	const auto root_str      = served_root.string();
	const auto candidate_str = candidate.string();
	if(candidate_str.size() <= root_str.size() || candidate_str.compare(0, root_str.size(), root_str) != 0 ||
	   candidate_str[root_str.size()] != std::filesystem::path::preferred_separator)
	{
		return std::nullopt;
	}

	if(!std::filesystem::is_regular_file(candidate, ec) || ec)
	{
		return std::nullopt;
	}

	return candidate;
}

bool attachment_resource::is_image_kind(std::string_view kind)
{
	return kind == "jpeg" || kind == "png";
}

std::string attachment_resource::mime_for_kind(std::string_view kind)
{
	if(kind == "jpeg")
	{
		return "image/jpeg";
	}
	if(kind == "png")
	{
		return "image/png";
	}
	if(kind == "pdf")
	{
		return "application/pdf";
	}
	if(kind == "csv")
	{
		return "text/csv";
	}
	if(kind == "txt")
	{
		return "text/plain";
	}
	// step, stl, f3d: no browser-meaningful MIME type exists for the CAD
	// formats. Unreachable for anything else -- kind has already passed
	// is_allowed_kind by the time this is called from handleRequest -- kept
	// as a defensive default rather than an unreachable-marked branch.
	return "application/octet-stream";
}

std::optional<std::string> attachment_resource::sanitize_disposition_filename(std::string_view raw)
{
	std::string out;
	out.reserve(raw.size());
	for(const unsigned char c: raw)
	{
		if(c == '"' || c == '\\')
		{
			out.push_back('_');
			continue;
		}
		if(c < 0x20 || c == 0x7F)
		{
			// Control characters, CR and LF included: dropped outright
			// rather than substituted with something else, so nothing here
			// can ever start a second header line.
			continue;
		}
		if(c > 0x7E)
		{
			// Non-ASCII: replaced rather than attempting RFC 5987
			// filename* encoding, which this suggested-name-only feature
			// does not need.
			out.push_back('_');
			continue;
		}
		out.push_back(static_cast<char>(c));
	}
	// A generous cap, not a security boundary: keeps a pathological query
	// value from growing the response header section without bound.
	if(out.size() > 200)
	{
		out.resize(200);
	}
	if(out.empty())
	{
		return std::nullopt;
	}
	return out;
}

std::optional<std::string> attachment_resource::disposition_for_kind(std::string_view kind)
{
	if(is_image_kind(kind))
	{
		return std::nullopt;
	}
	return "attachment";
}

bool attachment_resource::authorized(const auth::session_data& session)
{
	return session.logged_in && auth::can(session.capabilities, auth::capability::use_task_board);
}

std::vector<std::pair<std::string, std::string>> attachment_resource::hardened_headers()
{
	return {
	  {"Content-Security-Policy", "default-src 'none'; style-src 'unsafe-inline'; sandbox"},
	  {"X-Content-Type-Options", "nosniff"},
	};
}

void attachment_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	// Set before any branch below -- including every refusal -- so that "on
	// every attachment response" stays true for paths that never resolve to
	// a file and for requests that are not authorized, not only for the
	// success path. tier-2's first draft of this pattern (media_resource)
	// set these only on the success path; docs/known-issues.md records why
	// that was wrong.
	for(const auto& [name, value]: hardened_headers())
	{
		response.addHeader(name, value);
	}

	// Membership, checked first and refused identically to an unresolved
	// id: the site's ordinary 404, never a 403 or a sign-in prompt. Either
	// of those would disclose that a valid id exists behind the gate, the
	// same rule northtown_app::try_tasks_path applies to /tasks itself. A
	// fresh auth::user_db is opened per request rather than held as a
	// member: Wt's httpd may call handleRequest from more than one thread
	// concurrently, and Wt::Dbo::Session is not safe to share across
	// threads without its own synchronisation -- media::manifest_writer's
	// mutex exists for exactly this reason on the write side. A short-lived
	// read-only connection per request avoids needing one here.
	//
	// auth::read_only_session_lookup, not the ordinary constructor: the
	// ordinary one runs db::migrator::run (two transactions, including a
	// CREATE TABLE IF NOT EXISTS) and a CREATE UNIQUE INDEX IF NOT EXISTS
	// on every call -- schema-setup DDL that this handler would otherwise
	// run from an httpd worker thread on EVERY attachment fetch, five
	// times over for a task page with five photos, against a schema that
	// never changes here. See user_db.hpp's comment on
	// read_only_session_lookup_t for why skipping it is safe for this one
	// call site specifically.
	auth::session_data session;
	if(const auto* raw_token = request.getCookieValue(std::string{auth::session_cookie_name}); raw_token != nullptr)
	{
		auth::user_db users{m_db_path, auth::read_only_session_lookup};
		users.verify_session_token(*raw_token, session);
	}
	if(!authorized(session))
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	// Validated against the closed kind allow-list before the path ever
	// reaches the filesystem -- see parse_attachment_kind's comment for why
	// this exists as a distinct step from safe_resolve's containment check.
	const auto kind = parse_attachment_kind(request.pathInfo());
	if(!kind.has_value())
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	const auto resolved = safe_resolve(m_media_dir, request.pathInfo());
	if(!resolved.has_value())
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	std::ifstream file{*resolved, std::ios::binary};
	if(!file)
	{
		response.setStatus(404);
		response.setMimeType("text/plain");
		response.out() << "Not found";
		return;
	}

	if(const auto disposition = disposition_for_kind(*kind); disposition.has_value())
	{
		response.addHeader("Content-Disposition", *disposition);
	}

	response.setMimeType(mime_for_kind(*kind));
	response.out() << file.rdbuf();
}
