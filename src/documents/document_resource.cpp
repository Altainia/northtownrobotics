#include "document_resource.hpp"

#include <Wt/Dbo/Exception.h>
#include <Wt/Http/Request.h>
#include <Wt/Http/Response.h>

#include <algorithm>
#include <iostream>
#include <limits>
#include <system_error>
#include <utility>

#include "auth/session_cookie.hpp"
#include "auth/user_db.hpp"
#include "documents/document.hpp"
#include "documents/document_db.hpp"
#include "documents/document_store.hpp"
#include "media/download_headers.hpp"
#include "media/file_types.hpp"
#include "media/resolve_within.hpp"
#include "db/shared_connection.hpp"

namespace
{
	// The site's ordinary 404, the same at every refusal: that sameness is
	// what keeps a refusal from saying a document is there.
	document_resource::reply refusal()
	{
		document_resource::reply r;
		r.status  = 404;
		r.mime    = "text/plain";
		r.headers = media::private_file_headers();
		r.body    = "Not found";
		return r;
	}
} // namespace

document_resource::document_resource(std::filesystem::path media_dir, std::string db_path):
  m_media_dir{std::move(media_dir)}, m_db_path{std::move(db_path)}
{
}

document_resource::~document_resource()
{
	beingDeleted();
}

std::optional<long long> document_resource::parse_document_id(const std::string& request_path)
{
	std::string_view sv{request_path};
	if(sv.starts_with('/'))
	{
		sv.remove_prefix(1);
	}
	// Digits only, no leading zero (so "0" and "012" are refused, and one id
	// has one spelling), and short enough that it cannot overflow.
	if(sv.empty() || sv.front() == '0' || sv.size() > std::numeric_limits<long long>::digits10 ||
	   !std::ranges::all_of(sv, [](char c) { return c >= '0' && c <= '9'; }))
	{
		return std::nullopt;
	}
	long long id = 0;
	for(const char c: sv)
	{
		id = id * 10 + (c - '0');
	}
	return id;
}

std::string document_resource::disposition_for(std::string_view display_name, std::string_view kind)
{
	const std::string default_name = "document." + std::string{kind};
	const std::string real_name    = display_name.empty() ? default_name : std::string{display_name};
	auto              fallback     = media::disposition_fallback_name(real_name);
	if(fallback.empty())
	{
		fallback = default_name;
	}
	return "attachment; filename=\"" + fallback + "\"; filename*=UTF-8''" + media::rfc5987_encode(real_name);
}

document_resource::reply document_resource::answer(const auth::session_data&    session,
                                                   const std::filesystem::path& media_dir,
                                                   const std::string& db_path, const std::string& request_path)
{
	// Signed out is refused before the database is opened at all.
	if(!session.logged_in)
	{
		return refusal();
	}
	const auto id = parse_document_id(request_path);
	if(!id.has_value())
	{
		return refusal();
	}

	// The row, read fresh: a role ticked off, or a member's role changed, is
	// the 404 at the very next request.
	std::optional<documents::document_entry> row;
	try
	{
		documents::document_db db{db_path, documents::read_only_lookup};
		row = db.find(*id);
	}
	catch(const Wt::Dbo::Exception& e)
	{
		std::cerr << "documents: /document/" << *id << " could not be read: " << e.what() << "\n";
		return refusal();
	}
	// A link has no file to send, whoever asks: the same 404, before any
	// path is built.
	if(!row.has_value() || row->is_link() || !documents::may_open(session, row->roles) ||
	   !media::is_served_kind(row->kind))
	{
		return refusal();
	}

	// Built from the row (id and kind), never from the request, then
	// contained by the one rule: a symlink in media/documents/ pointing out
	// is refused.
	// stored_path over an empty root is "documents/<id>.<kind>", the
	// relative form resolve_within takes.
	const auto      relative = documents::stored_path({}, row->id, row->kind).generic_string();
	const auto      resolved = media::resolve_within(media_dir, documents::documents_dirname, relative);
	std::error_code ec;
	if(!resolved.has_value() || !std::filesystem::is_regular_file(*resolved, ec) || ec)
	{
		return refusal();
	}

	reply r;
	r.file.emplace(*resolved, std::ios::binary);
	if(!*r.file)
	{
		return refusal();
	}
	r.status  = 200;
	r.mime    = std::string{media::mime_for_kind(row->kind)};
	r.headers = media::private_file_headers();
	r.headers.emplace_back("Content-Disposition", disposition_for(row->display_name, row->kind));
	return r;
}

void document_resource::handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response)
{
	// This thread's database sessions, put back to rest after whatever
	// ran on it last (db/shared_connection.hpp).
	db::settle_this_thread();
	// The session, as attachment_resource reads it: a fresh read-only
	// user_db per request (Wt's httpd calls this from several threads; a
	// Dbo session is not shared across them), verifying the cookie's token
	// against the database now.
	auth::session_data session;
	if(const auto* raw_token =
	     request.getCookieValue(std::string{auth::session_cookie_name_for(request.urlScheme() == "https")});
	   raw_token != nullptr)
	{
		auth::user_db users{m_db_path, auth::read_only_session_lookup};
		users.verify_session_token(*raw_token, session);
	}

	auto r = answer(session, m_media_dir, m_db_path, request.pathInfo());
	// Every header answer() chose, the hardened ones on a refusal too.
	for(const auto& [name, value]: r.headers)
	{
		response.addHeader(name, value);
	}
	response.setStatus(r.status);
	response.setMimeType(r.mime);
	if(r.file.has_value())
	{
		response.out() << r.file->rdbuf();
	}
	else
	{
		response.out() << r.body;
	}
}
