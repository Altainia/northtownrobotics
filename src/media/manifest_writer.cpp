#include "manifest_writer.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

namespace
{
	std::string read_file(const std::filesystem::path& path)
	{
		std::ifstream     in{path, std::ios::binary};
		std::stringstream buffer;
		buffer << in.rdbuf();
		return buffer.str();
	}

	// Local time, seconds resolution, with a counter appended when two saves
	// land inside the same second. A backup silently overwriting the backup
	// taken a moment earlier is the one way this directory could fail to be
	// the rollback it exists to be.
	std::filesystem::path unused_backup_path(const std::filesystem::path& directory)
	{
		const auto now  = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
		std::tm    local{};
		::localtime_r(&now, &local);

		char stamp[32] = {};
		std::strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);

		const auto base = directory / (std::string{"manifest-"} + stamp + ".json");
		if(!std::filesystem::exists(base))
		{
			return base;
		}
		for(int suffix = 2; suffix < 1000; ++suffix)
		{
			const auto candidate = directory / (std::string{"manifest-"} + stamp + "-" + std::to_string(suffix) + ".json");
			if(!std::filesystem::exists(candidate))
			{
				return candidate;
			}
		}
		return {};
	}

	// Temp file in the same directory, fsync, rename over the target, then
	// fsync the directory so the rename itself is durable. Same directory
	// because rename(2) is only atomic within one filesystem.
	//
	// Returns an error string, empty on success. The temp file is removed on
	// every failure path: a stray manifest.json.tmp-1234 beside the real one is
	// exactly the sort of thing a backup script picks up later.
	std::string write_atomically(const std::filesystem::path& target, const std::string& text)
	{
		const auto directory = target.parent_path();
		const auto temp      = directory / (target.filename().string() + ".tmp-" + std::to_string(::getpid()));

		const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if(fd < 0)
		{
			return "could not create a temporary file beside " + target.string();
		}

		std::size_t written = 0;
		while(written < text.size())
		{
			const auto wrote = ::write(fd, text.data() + written, text.size() - written);
			if(wrote <= 0)
			{
				::close(fd);
				std::error_code ec;
				std::filesystem::remove(temp, ec);
				return "could not write " + target.string();
			}
			written += static_cast<std::size_t>(wrote);
		}

		// Before the rename, not after: a rename that lands before the data is
		// flushed can leave a correctly-named, empty manifest after a crash,
		// which is the one outcome the temp-file dance exists to prevent.
		if(::fsync(fd) != 0)
		{
			::close(fd);
			std::error_code ec;
			std::filesystem::remove(temp, ec);
			return "could not flush " + target.string() + " to disk";
		}
		::close(fd);

		std::error_code ec;
		std::filesystem::rename(temp, target, ec);
		if(ec)
		{
			std::error_code cleanup;
			std::filesystem::remove(temp, cleanup);
			return "could not replace " + target.string() + ": " + ec.message();
		}

		// Durability of the rename itself.
		const int dir_fd = ::open(directory.c_str(), O_RDONLY | O_DIRECTORY);
		if(dir_fd >= 0)
		{
			::fsync(dir_fd);
			::close(dir_fd);
		}

		return {};
	}
} // namespace

namespace media
{
	manifest_writer::manifest_writer(media_db& db, std::filesystem::path media_dir):
	  m_db{db}, m_media_dir{std::move(media_dir)}
	{
	}

	std::filesystem::path manifest_writer::manifest_path() const
	{
		return m_media_dir / manifest_filename;
	}

	std::filesystem::path manifest_writer::backups_dir() const
	{
		// Inside the gitignored store, on the same side of the privacy boundary
		// as the manifest itself. A backup of the manifest is a copy of every
		// staff contact and alumni entry it holds.
		return m_media_dir / "backups";
	}

	loaded_manifest manifest_writer::load()
	{
		loaded_manifest loaded;

		std::error_code ec;
		if(!std::filesystem::exists(manifest_path(), ec) || ec)
		{
			// Not an error. A fresh checkout that has never run
			// provision-media.sh has no manifest, and the first save creates it.
			return loaded;
		}

		loaded.exists       = true;
		loaded.on_disk_text = read_file(manifest_path());

		auto parsed      = parse_manifest(loaded.on_disk_text, manifest_path().string());
		loaded.errors    = std::move(parsed.errors);

		manifest_document accepted;
		for(auto& error: validate_manifest(parsed.document, m_media_dir, accepted))
		{
			loaded.errors.push_back(std::move(error));
		}

		// The parsed document, not the accepted one: an editor has to show a
		// coach the entry that is wrong so they can fix it. Showing only the
		// entries that validated would make a broken row invisible in the one
		// screen built to repair it — and a save would then silently drop it.
		loaded.document = std::move(parsed.document);
		return loaded;
	}

	save_result manifest_writer::save(const manifest_document& candidate, const std::string& expected_on_disk_text)
	{
		const std::lock_guard<std::mutex> guard{m_write_lock};

		save_result result;

		// 1. Re-read and compare. Hand-editing media/manifest.json is
		// documented and supported, so a change underneath is expected rather
		// than exotic. The comparison is over the whole file rather than a
		// timestamp or a size: those are both cheap to fool and this is the
		// check standing between the CMS and someone else's edit.
		std::error_code ec;
		const bool      exists = std::filesystem::exists(manifest_path(), ec) && !ec;
		const std::string current = exists ? read_file(manifest_path()) : std::string{};
		if(current != expected_on_disk_text)
		{
			result.changed_on_disk = true;
			result.errors.push_back(
			  "The media manifest changed on disk since this screen loaded it — someone edited it by hand, or "
			  "in another window. Nothing was written. Reload to see what it says now.");
			return result;
		}

		// 2. Validate in memory. The file is never where a bad document is
		// discovered, because a single error anywhere in the manifest disables
		// reconciliation for every category — a broken manifest is a silently
		// disabled takedown.
		manifest_document accepted;
		result.errors = validate_manifest(candidate, m_media_dir, accepted);
		if(!result.errors.empty())
		{
			return result;
		}

		const auto text = serialise_manifest(candidate);

		// Belt and braces, and cheap: re-parse and re-validate what is about to
		// be written. validate_manifest saw the in-memory document; this sees
		// the bytes. A serialiser bug that produced unparseable output would
		// otherwise be discovered by the next server start.
		auto round_trip = parse_manifest(text, "the manifest about to be written");
		if(!round_trip.errors.empty())
		{
			result.errors = std::move(round_trip.errors);
			return result;
		}

		// 3. Back up.
		if(exists)
		{
			std::filesystem::create_directories(backups_dir(), ec);
			if(ec)
			{
				result.errors.push_back("Could not create " + backups_dir().string() + ": " + ec.message() +
				                        ". Nothing was written.");
				return result;
			}

			const auto backup = unused_backup_path(backups_dir());
			if(backup.empty())
			{
				result.errors.push_back("Could not find an unused backup filename in " + backups_dir().string() +
				                        ". Nothing was written.");
				return result;
			}

			std::filesystem::copy_file(manifest_path(), backup, std::filesystem::copy_options::none, ec);
			if(ec)
			{
				// Refuse rather than proceed. A save that cannot be rolled back
				// is exactly the save someone will want to roll back.
				result.errors.push_back("Could not back up the current manifest to " + backup.string() + ": " +
				                        ec.message() + ". Nothing was written.");
				return result;
			}
			result.backup = backup;
		}

		// 4. Write atomically.
		if(const auto error = write_atomically(manifest_path(), text); !error.empty())
		{
			result.errors.push_back(error + ". The previous manifest is intact.");
			result.backup.clear();
			return result;
		}

		// 5. Re-scan, so the derived database and the editor agree before the
		// screen redraws. This is what makes a takedown take effect without a
		// restart.
		result.rescan = scan(m_db, m_media_dir);
		result.ok     = true;
		return result;
	}
} // namespace media
