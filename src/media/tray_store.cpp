#include "tray_store.hpp"

#include <Wt/WDateTime.h>

#include <atomic>
#include <fstream>
#include <system_error>

#include <unistd.h>

#include "media/image_shrink.hpp"
#include "media/resolve_within.hpp"
#include "media/upload_guard.hpp"

namespace media
{
	std::string next_tray_key(std::string_view yyyy_mm_dd, const std::set<std::string>& taken)
	{
		const std::string prefix = "photo." + std::string{yyyy_mm_dd} + "-";
		for(int n = 1;; ++n)
		{
			auto candidate = prefix + std::to_string(n);
			if(!taken.contains(candidate))
			{
				return candidate;
			}
		}
	}

	std::string accept_tray_upload(tray_db&                     tray,
	                               const std::filesystem::path& media_dir,
	                               const std::set<std::string>& taken_keys,
	                               const std::string&           bytes,
	                               const std::string&           original_name,
	                               long long                    uploader,
	                               std::string_view             date,
	                               tray_photo*                  out)
	{
		if(bytes.size() > max_received_bytes)
		{
			return "That file is larger than 40 MB. Nothing was uploaded.";
		}
		const auto kind = sniff(bytes);
		if(!kind.has_value())
		{
			return "That file is not a JPEG, PNG, WebP or SVG. The name it was given does not decide this — the "
			       "contents do.";
		}

		// The gate, and the SVG cleaner's output. A raster's stripped bytes are
		// not stored: shrink_image needs the orientation and profile that
		// stripping removes, and drops all metadata itself.
		auto stored = strip_metadata(bytes);
		if(!stored.error.empty())
		{
			return stored.error;
		}
		int width  = 0;
		int height = 0;
		if(*kind != image_kind::svg)
		{
			auto shrunk = shrink_image(bytes);
			if(!shrunk.error.empty())
			{
				return shrunk.error;
			}
			if(shrunk.bytes.size() > max_upload_bytes)
			{
				return "This photo is still over 8 MB after resizing. Nothing was uploaded.";
			}
			stored.bytes = std::move(shrunk.bytes);
			width        = shrunk.width;
			height       = shrunk.height;
		}

		std::set<std::string> taken = taken_keys;
		for(const auto& p: tray.list())
		{
			taken.insert(p.key);
		}
		const auto key  = next_tray_key(date, taken);
		const auto file = key.substr(std::string_view{"photo."}.size()) + extension_for(*kind);

		const auto dir = media_dir / std::string{tray_dirname};
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		if(ec)
		{
			return "The photo could not be saved. Nothing was uploaded.";
		}
		const auto final_path = resolve_within(media_dir, tray_dirname, std::string{tray_dirname} + "/" + file);
		if(!final_path.has_value())
		{
			return "The photo could not be saved. Nothing was uploaded.";
		}
		static std::atomic<unsigned> serial{0};
		const auto                   temp = dir / (".upload-" + std::to_string(::getpid()) + "-" + std::to_string(serial++));
		{
			std::ofstream f{temp, std::ios::binary};
			f.write(stored.bytes.data(), static_cast<std::streamsize>(stored.bytes.size()));
			f.close();
			if(!f)
			{
				std::filesystem::remove(temp, ec);
				return "The photo could not be saved. Nothing was uploaded.";
			}
		}
		std::filesystem::rename(temp, *final_path, ec);
		if(ec)
		{
			std::filesystem::remove(temp, ec);
			return "The photo could not be saved. Nothing was uploaded.";
		}

		tray_photo row;
		row.key           = key;
		row.file          = file;
		row.original_name = original_name;
		row.uploaded_by   = uploader;
		row.uploaded_at   = Wt::WDateTime::currentDateTime();
		row.width         = width;
		row.height        = height;
		row.id            = tray.add(row);
		if(row.id == 0)
		{
			std::filesystem::remove(*final_path, ec);
			return "Another upload took that name at the same moment. Nothing was uploaded; try again.";
		}
		if(out != nullptr)
		{
			*out = row;
		}
		return {};
	}

	std::string delete_tray_photo(tray_db& tray, const std::filesystem::path& media_dir, long long id)
	{
		const auto photo = tray.find(id);
		if(!photo.has_value())
		{
			return "That photo is no longer in the tray.";
		}
		const auto path = resolve_within(media_dir, tray_dirname, std::string{tray_dirname} + "/" + photo->file);
		if(!path.has_value())
		{
			return "That photo's file could not be found, so nothing was deleted.";
		}
		std::error_code ec;
		std::filesystem::remove(*path, ec);
		if(ec)
		{
			return "That photo's file could not be deleted, so nothing was removed.";
		}
		tray.remove(id);
		return {};
	}
} // namespace media
