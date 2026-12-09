#include "tray_store.hpp"

#include <Wt/Dbo/Exception.h>
#include <Wt/WDateTime.h>

#include <atomic>
#include <fstream>
#include <iostream>
#include <system_error>

#include <unistd.h>

#include "db/lock_fault.hpp"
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
		auto prepared = prepare_upload(bytes);
		if(!prepared.error.empty())
		{
			return prepared.error;
		}

		const auto dir = media_dir / std::string{tray_dirname};
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		if(ec)
		{
			return "The photo could not be saved. Nothing was uploaded.";
		}

		// The temp file first, so every later step is a rename or a row.
		static std::atomic<unsigned> serial{0};
		const auto                   temp = dir / (".upload-" + std::to_string(::getpid()) + "-" + std::to_string(serial++));
		{
			std::ofstream f{temp, std::ios::binary};
			f.write(prepared.bytes.data(), static_cast<std::streamsize>(prepared.bytes.size()));
			f.close();
			if(!f)
			{
				std::filesystem::remove(temp, ec);
				return "The photo could not be saved. Nothing was uploaded.";
			}
		}

		// Reserve the row BEFORE the file takes its name: add() refuses a key
		// already in the tray under BEGIN IMMEDIATE, so two uploads can never
		// both own one, and a rename never replaces another upload's file. A
		// refused key means someone else took it: choose again.
		std::set<std::string> taken = taken_keys;
		tray_photo            row;
		bool                  placed = false;
		for(int attempt = 0; attempt < 50; ++attempt)
		{
			for(const auto& p: tray.list())
			{
				taken.insert(p.key);
			}
			row.key           = next_tray_key(date, taken);
			row.file          = row.key.substr(std::string_view{"photo."}.size()) + extension_for(prepared.kind);
			row.original_name = original_name;
			row.uploaded_by   = uploader;
			row.uploaded_at   = Wt::WDateTime::currentDateTime();
			row.width         = prepared.width;
			row.height        = prepared.height;
			try
			{
				row.id = tray.add(row);
			}
			catch(...)
			{
				std::filesystem::remove(temp, ec);
				throw;
			}
			if(row.id != 0)
			{
				// A hard link fails when the name exists, where rename would
				// replace it: a file with no row (copied in by hand, or left
				// by a crash) is never overwritten; its key is skipped.
				const auto final_path =
				  resolve_within(media_dir, tray_dirname, std::string{tray_dirname} + "/" + row.file);
				if(final_path.has_value())
				{
					std::filesystem::create_hard_link(temp, *final_path, ec);
					if(!ec)
					{
						placed = true;
						break;
					}
				}
				tray.remove(row.id);
				row.id = 0;
			}
			taken.insert(row.key);
		}
		std::filesystem::remove(temp, ec);
		if(!placed)
		{
			return "The photo could not be saved. Nothing was uploaded.";
		}
		if(out != nullptr)
		{
			*out = row;
		}
		return {};
	}

	std::string delete_tray_photo(tray_db& tray, const std::filesystem::path& media_dir, long long id,
	                              const std::function<std::string(const tray_photo&)>& in_use)
	{
		// Set once the file is gone: a failure after it cannot say "nothing
		// was removed".
		bool file_removed = false;
		try
		{
			const auto answer = tray.remove_after(id, [&](const tray_photo& photo) -> std::string {
				// Under the write lock: drafts and working copies are in this
				// database file too, so none can be saved between this answer
				// and the row's delete.
				if(in_use)
				{
					if(auto used = in_use(photo); !used.empty())
					{
						return used;
					}
				}
				const auto path =
				  resolve_within(media_dir, tray_dirname, std::string{tray_dirname} + "/" + photo.file);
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
				file_removed = true;
				return {};
			});
			if(!answer.has_value())
			{
				return "That photo is no longer in the tray.";
			}
			return *answer;
		}
		catch(const Wt::Dbo::Exception& e)
		{
			const bool lock = db::is_lock_fault(e);
			std::cerr << "media: deleting tray photo " << id << " failed"
			          << (lock ? " (the database was busy)" : "") << (file_removed ? " after its file was removed" : "")
			          << ": " << e.what() << "\n";
			if(file_removed)
			{
				// The row stays, naming a file that is gone; a second Delete
				// drops it through the missing-file path.
				return "That photo's file was deleted, but the tray could not be updated, so it is still listed. "
				       "Delete it again to remove it.";
			}
			if(lock)
			{
				return "That photo could not be deleted just now, so nothing was removed. Try again in a moment.";
			}
			return "That photo could not be deleted, so nothing was removed.";
		}
	}
} // namespace media
