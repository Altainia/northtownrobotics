#include "media_store.hpp"

#include <algorithm>
#include <string>
#include <system_error>

namespace media
{
	namespace
	{
		constexpr std::string_view img_prefix     = "img/";
		constexpr std::string_view pending_prefix = "pending/";

		// How many times a flip (step 4) is retried when the manifest changed
		// between its own reload and its save. A dashboard load and an upload
		// finishing the same key at once is the expected cause; a hand edit
		// in progress is the other, and three tries is enough to tell the
		// two apart.
		constexpr int flip_attempts = 3;

		// Step 3: the staged file appears at img/<file> in one rename, so
		// nothing ever reads a half-copied image there. The temporary is made
		// in pending/, never in img/, so the only file img/ ever gains is the
		// finished one — and a leftover temporary from a crash sits where
		// nothing serves it.
		std::string publish(const std::filesystem::path& staged, const std::filesystem::path& published)
		{
			std::error_code ec;
			std::filesystem::create_directories(published.parent_path(), ec);
			if(ec)
			{
				return "An unfinished upload could not be finished: the image directory could not be created.";
			}

			auto temporary = staged;
			temporary += ".publishing";
			std::filesystem::remove(temporary, ec);

			// A hard link costs nothing and shares the bytes; a copy is the
			// fallback for a filesystem that refuses links.
			std::filesystem::create_hard_link(staged, temporary, ec);
			if(ec)
			{
				ec.clear();
				std::filesystem::copy_file(staged, temporary, std::filesystem::copy_options::overwrite_existing, ec);
			}
			if(ec)
			{
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return "An unfinished upload could not be finished: its file could not be copied into the image "
				       "directory.";
			}

			std::filesystem::rename(temporary, published, ec);
			if(ec)
			{
				std::error_code ignored;
				std::filesystem::remove(temporary, ignored);
				return "An unfinished upload could not be finished: its file could not be moved into the image "
				       "directory.";
			}
			return {};
		}

		// Step 3 is already done when img/<file> IS the staged file (a hard
		// link that survived a crash). Byte-identical is not enough on its
		// own to skip: re-publishing an identical copy is harmless, and
		// skipping a DIFFERENT one would leave a re-upload's old image live.
		bool already_published(const std::filesystem::path& staged, const std::filesystem::path& published)
		{
			std::error_code ec;
			if(!std::filesystem::exists(published, ec) || ec)
			{
				return false;
			}
			const bool same = std::filesystem::equivalent(staged, published, ec);
			return same && !ec;
		}
	} // namespace

	bool is_pending_path(std::string_view relative_path)
	{
		return relative_path.starts_with(pending_prefix);
	}

	std::optional<std::filesystem::path> store_file(const std::filesystem::path& media_dir,
	                                                const std::string&           relative_path)
	{
		const std::string_view view{relative_path};
		std::string_view       rest;
		if(view.starts_with(img_prefix))
		{
			rest = view.substr(img_prefix.size());
		}
		else if(view.starts_with(pending_prefix))
		{
			rest = view.substr(pending_prefix.size());
		}
		else
		{
			return std::nullopt;
		}
		if(rest.empty())
		{
			return std::nullopt;
		}

		// Every segment after the directory: non-empty, and neither "." nor
		// "..". A backslash is refused too, so the rule does not depend on
		// which platform reads it.
		std::size_t start = 0;
		while(start <= rest.size())
		{
			const auto end     = rest.find('/', start);
			const auto segment = rest.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start);
			if(segment.empty() || segment == "." || segment == ".." || segment.find('\\') != std::string_view::npos)
			{
				return std::nullopt;
			}
			if(end == std::string_view::npos)
			{
				break;
			}
			start = end + 1;
		}
		return media_dir / relative_path;
	}

	std::string finish_pending_upload(manifest_writer&             writer,
	                                  const std::filesystem::path& media_dir,
	                                  const std::string&           key)
	{
		for(int attempt = 0; attempt < flip_attempts; ++attempt)
		{
			auto loaded = writer.load();
			if(!loaded.errors.empty())
			{
				return "An unfinished upload could not be finished: the media manifest could not be read.";
			}

			auto& assets = loaded.document.assets;
			const auto entry =
			  std::ranges::find_if(assets, [&key](const asset_entry& a) { return a.key == key; });
			if(entry == assets.end() || !is_pending_path(entry->path))
			{
				// Gone, or already finished: nothing to do.
				return {};
			}

			const auto staged = store_file(media_dir, entry->path);
			if(!staged.has_value())
			{
				return "An unfinished upload could not be finished: its entry names a file outside the media "
				       "directory.";
			}
			const auto published_relative = std::string{img_prefix} + entry->path.substr(pending_prefix.size());
			const auto published          = media_dir / published_relative;

			// Step 3, skipped when it is already done.
			std::error_code ec;
			if(std::filesystem::exists(*staged, ec))
			{
				if(!already_published(*staged, published))
				{
					if(auto error = publish(*staged, published); !error.empty())
					{
						return error;
					}
				}
			}
			else if(!std::filesystem::exists(published, ec))
			{
				// Neither copy exists. The manifest already fails validation
				// on this entry; flipping it would not make that better.
				return "An unfinished upload could not be finished: its file is missing.";
			}

			// Step 4. img/<file> exists now, so the flipped entry validates.
			entry->path       = published_relative;
			const auto result = writer.save(loaded.document, loaded.on_disk_text);
			if(!result.ok)
			{
				if(result.changed_on_disk)
				{
					continue;
				}
				// The writer's own errors name keys; a count does not.
				return "An unfinished upload could not be finished: the manifest refused the change (" +
				       std::to_string(result.errors.size()) + " problem(s)).";
			}

			// Step 5. A failure here leaves a pending/ file nothing names: an
			// unlisted file, not an invalid manifest.
			std::filesystem::remove(*staged, ec);
			if(ec)
			{
				return "An upload was published, but its staging copy could not be removed.";
			}
			if(result.rescan_incomplete)
			{
				return "An upload was published, but the site's own copy could not be refreshed, so it may not "
				       "appear until the server is restarted.";
			}
			return {};
		}
		return "An unfinished upload could not be finished: the manifest kept changing underneath it. It will be "
		       "tried again.";
	}

	std::vector<std::string> finish_pending_uploads(manifest_writer& writer, const std::filesystem::path& media_dir)
	{
		const auto loaded = writer.load();
		if(!loaded.errors.empty())
		{
			return {"Unfinished uploads could not be checked: the media manifest could not be read."};
		}

		std::vector<std::string> errors;
		for(const auto& asset: loaded.document.assets)
		{
			if(!is_pending_path(asset.path))
			{
				continue;
			}
			if(auto error = finish_pending_upload(writer, media_dir, asset.key); !error.empty())
			{
				errors.push_back(std::move(error));
			}
		}
		return errors;
	}

	bool path_named_by_other_entry(const manifest_document& doc,
	                               const std::string&       relative_path,
	                               const std::string&       except_key)
	{
		return std::ranges::any_of(doc.assets, [&](const asset_entry& a)
		                           { return a.key != except_key && a.path == relative_path; });
	}
} // namespace media
