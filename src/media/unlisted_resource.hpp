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

// /unlisted/<relative path>: the admin-only preview of an image file that no
// image-list entry names (media::find_unlisted_files), for the dashboard's
// thumbnails and, later, the review popup.
//
// Such a file may be a student photograph that was never meant to be
// published — that is exactly why it is not in the image list — so this is a
// security boundary, and four rules hold on every request:
//
//   1. Only a signed-in session holding administer_site. Anyone else gets the
//      site's ordinary 404, byte-identical to "no such file": never a 403 or a
//      sign-in prompt, which would disclose that something is there. The same
//      rule /admin/ and /attachment/ follow.
//   2. Only a path is_store_relative_path accepts (img/ or pending/, no dot,
//      empty or backslash segment) that canonicalises to a regular file under
//      that same directory — media_resource's containment technique, so a
//      symlink out of img/ is refused too.
//   3. Only a file that is unlisted NOW. media/manifest.json is read fresh on
//      every request and never cached; a file any entry names — a listed
//      image, or an unfinished upload's pending/ file — is refused, so this
//      can never become a second route to a listed image. Entries are
//      compared as canonical files, not strings (see resolve). A manifest
//      that does not parse is refused outright: with it, what is listed
//      cannot be told.
//   4. Only bytes media::sniff recognises (JPEG, PNG, WebP or SVG), served as
//      that type. A non-image is a 404: nothing that is not a picture is ever
//      sent. An SVG here was placed by hand and is NOT cleaned — the CSP
//      below is what makes it inert, as for every served SVG.
//
// Every response, refusals included, carries hardened_headers(): no-store,
// private (an admin's browser must not keep the picture, nor a shared cache
// see it), and media_resource's CSP and nosniff.
//
// In production this MUST reach the app through Caddy and never be
// file-served, exactly as for /attachment/ — see the Caddyfile and
// docs/known-issues.md. A file_server rule would skip every check above.
class unlisted_resource: public Wt::WResource
{
public:
	unlisted_resource(std::filesystem::path media_dir, std::string db_path);
	~unlisted_resource() override;

	// A live session whose role holds administer_site. A bare bool, for the
	// reason attachment_resource::authorized gives: a reason code is a
	// temptation to answer differently.
	static bool authorized(const auth::session_data& session);

	// Set on every response before any branch. Pure data, taking no request
	// or outcome, because Wt::Http::Response cannot be constructed outside Wt
	// (see attachment_resource::hardened_headers) — so "every response" is
	// enforced by the signature: it cannot vary by an outcome it never sees.
	static std::vector<std::pair<std::string, std::string>> hardened_headers();

	// What a request is answered with when every rule above passes.
	struct preview
	{
		// Open, positioned at the first byte. The same handle the type was
		// sniffed from, so what is sent is what was checked.
		std::ifstream stream;
		std::string   mime;
	};

	// The whole decision, minus the session: `request_path` is the DECODED
	// path after the prefix (Wt's httpd percent-decodes before pathInfo()),
	// with or without one leading '/'. nullopt for anything that must 404.
	static std::optional<preview> resolve(const std::filesystem::path& media_dir, std::string_view request_path);

	// /unlisted/tray/<file>: the photo tray's files (drafts spec section 4).
	// Held by anyone who may upload photos, draft content or administer the
	// site; img/ and pending/ above stay administer_site's alone.
	static bool is_tray_path(std::string_view request_path);

	// The session half of the decision for a path: tray/ takes tray_authorized,
	// everything else (img/, pending/, anything unrecognised) takes
	// administer_site's authorized. handleRequest calls only this.
	static bool request_allowed(const auth::session_data& session, std::string_view request_path);

	static bool tray_authorized(const auth::session_data& session);

	// The tray's half of resolve: "tray/<file>" only, one plain file name,
	// canonical inside media/tray/ (a symlink out is refused), bytes sniffed
	// as an image. No manifest check: a tray file is by definition unlisted.
	static std::optional<preview> resolve_tray(const std::filesystem::path& media_dir,
	                                           std::string_view             request_path);

	// Everything handleRequest decides after the session lookup: the session
	// rule for the path, then the resolver for its directory. nullopt means
	// the site's 404. The path is taken BY VALUE, owned: handleRequest passes
	// request.pathInfo(), a temporary, and a std::string_view of it dangled
	// (every tray file was a 404) until this was split out and tested with a
	// temporary.
	static std::optional<preview> serve(const auth::session_data& session, const std::filesystem::path& media_dir,
	                                    std::string request_path);

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	// The site's ordinary 404, identical at every refusal point.
	static void refuse(Wt::Http::Response& response);

	std::filesystem::path m_media_dir;
	std::string           m_db_path;
};
