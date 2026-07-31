#pragma once

#include <Wt/WResource.h>

#include <filesystem>
#include <optional>
#include <string>

// Serves files from the media directory, which sits outside Wt's docroot and
// therefore cannot be served statically.
//
// In production Caddy serves /media/* straight from disk and requests never
// reach this class; it exists so local development needs no reverse proxy.
class media_resource: public Wt::WResource
{
public:
	explicit media_resource(std::filesystem::path media_dir);
	~media_resource() override;

	// Resolve request_path under root, or nothing if it escapes the root or
	// names a file that is not there. The path comes from the URL, so
	// containment is the whole job.
	static std::optional<std::filesystem::path> safe_resolve(const std::filesystem::path& root,
	                                                         const std::string&           request_path);

protected:
	void handleRequest(const Wt::Http::Request& request, Wt::Http::Response& response) override;

private:
	std::filesystem::path m_media_dir;
};
