#include "manifest_writer.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <system_error>
#include <utility>
#include "text.hpp"

namespace
{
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

		// rename() replaces the inode outright, so nothing about the file it
		// replaces — including its mode — survives unless carried over by
		// hand. An operator who tightened media/manifest.json to 0600 must
		// not find it back at whatever the temp file's creation mode was
		// after the next CMS edit. No existing target (first save into a
		// fresh checkout) gets 0600 rather than a world-readable default:
		// this file is the site's privacy boundary from the moment it exists.
		mode_t     mode = S_IRUSR | S_IWUSR;
		struct stat existing{};
		if(::stat(target.c_str(), &existing) == 0)
		{
			mode = existing.st_mode & 07777;
		}

		const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
		if(fd < 0)
		{
			return "could not create a temporary file beside " + target.string();
		}

		// fchmod rather than trusting open()'s mode argument: that argument
		// is filtered through the process umask, which would not reliably
		// reproduce 0600 (if the umask is looser) or the target's exact mode
		// (if it is tighter than the umask allows open() to grant directly).
		if(::fchmod(fd, mode) != 0)
		{
			::close(fd);
			std::error_code ec;
			std::filesystem::remove(temp, ec);
			return "could not set permissions on the temporary file beside " + target.string();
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

	// The errors of `errors` that `baseline` does not account for, each
	// baseline error covering one occurrence of the same sentence.
	//
	// Matching by exact sentence is sound only because the migration's
	// candidate is the file on disk plus "places" and words moved onto
	// entries: every entry the file had is still there under the same
	// category, key and position, so an error it already had is spelled the
	// same way twice. A migration that renamed, reordered or dropped entries
	// would spell an old error differently (it would be refused as new), or
	// could hide a new error behind an old one's sentence.
	std::vector<std::string> errors_not_in(std::vector<std::string> errors, std::vector<std::string> baseline)
	{
		std::vector<std::string> beyond;
		for(auto& error: errors)
		{
			if(const auto found = std::ranges::find(baseline, error); found != baseline.end())
			{
				baseline.erase(found);
				continue;
			}
			beyond.push_back(std::move(error));
		}
		return beyond;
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
			// provision-media.sh has no manifest, and the first save creates it,
			// already migrated to per-place words: there are no image words to
			// carry, and a manifest born without "places" would refuse every
			// place's words (save_mode) until a restart migrated it.
			loaded.document.has_places_section = true;
			return loaded;
		}

		loaded.exists       = true;
		// value_or(""): the exists() check above has already separated "no
		// manifest yet" from "a manifest that will not open", and both of the
		// remaining failure shapes are reported by parse_manifest below.
		loaded.on_disk_text = text::read_file(manifest_path()).value_or(std::string{});

		auto parsed      = parse_manifest(loaded.on_disk_text, manifest_path().string());
		loaded.parse_failed = !parsed.errors.empty();
		loaded.errors       = std::move(parsed.errors);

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

	std::unique_lock<std::recursive_mutex> manifest_writer::hold_writes()
	{
		return std::unique_lock<std::recursive_mutex>{m_write_lock};
	}

	scan_result manifest_writer::rescan()
	{
		const std::lock_guard<std::recursive_mutex> guard{m_write_lock};
		return scan(m_db, m_media_dir);
	}

	save_result manifest_writer::save(const manifest_document& candidate,
	                                  const std::string&       expected_on_disk_text,
	                                  save_mode                mode,
	                                  rescan_after             rescan)
	{
		const std::lock_guard<std::recursive_mutex> guard{m_write_lock};

		save_result result;

		// 1. Re-read what is on disk now.
		std::error_code ec;
		const bool      exists = std::filesystem::exists(manifest_path(), ec) && !ec;
		const std::string current = exists ? text::read_file(manifest_path()).value_or(std::string{}) : std::string{};

		// 1a. It must parse. parse_manifest DROPS what it cannot parse: a
		// syntax error discards the whole document, a non-array category
		// discards that whole category. The byte-comparison in 1b cannot
		// substitute for this — a coach who loaded this exact broken file has
		// expected_on_disk_text == current, so the comparison would pass
		// straight through, and the save below would write a document
		// missing everything the parse error silently dropped, then re-scan
		// cleanly and prune every row the parser never saw. Hand-editing the
		// manifest is documented and supported, so this precondition is
		// expected, not exotic — it is exactly what a stray trailing comma
		// produces.
		bool                     on_disk_migrated = true;
		std::vector<std::string> on_disk_errors;
		if(exists)
		{
			auto current_parsed = parse_manifest(current, manifest_path().string());
			on_disk_migrated    = current_parsed.document.has_places_section;
			if(current_parsed.errors.empty() && mode == save_mode::alt_migration)
			{
				manifest_document current_accepted;
				on_disk_errors = validate_manifest(current_parsed.document, m_media_dir, current_accepted);
			}
			if(!current_parsed.errors.empty())
			{
				result.unreadable_on_disk = true;
				result.errors.push_back(
				  "The media manifest on disk cannot be read, so saving would discard whatever it currently "
				  "contains. Nothing was written. Repair the file by hand, then reload this screen.");
				for(auto& error: current_parsed.errors)
				{
					result.errors.push_back(std::move(error));
				}
				return result;
			}
		}

		// 1b. Compare against what the caller loaded. Hand-editing
		// media/manifest.json is documented and supported, so a change
		// underneath is expected rather than exotic. The comparison is over
		// the whole file rather than a timestamp or a size: those are both
		// cheap to fool and this is the check standing between the CMS and
		// someone else's edit.
		if(current != expected_on_disk_text)
		{
			result.changed_on_disk = true;
			result.errors.push_back(
			  "The media manifest changed on disk since this screen loaded it — someone edited it by hand, or "
			  "in another window. Nothing was written. Reload to see what it says now.");
			return result;
		}

		// 1c. The first "places" is the migration's to write. Once written,
		// no image writes its own alt or credit and the migration never runs
		// again, so any other save writing it would drop every other image's
		// words for good (see save_mode). No file at all has no words to
		// lose.
		const bool writes_places = candidate.has_places_section || !candidate.places.empty();
		if(writes_places && !on_disk_migrated && mode != save_mode::alt_migration)
		{
			result.unmigrated_on_disk = true;
			result.errors.emplace_back(unmigrated_sentence);
			return result;
		}
		// And the reverse: a candidate without the mark over a migrated file
		// writes no place (serialise_manifest writes "places" only with the
		// mark) and no image's words, so every place's words would be gone
		// with nothing left for a migration to copy. No file at all has none.
		if(exists && on_disk_migrated && !candidate.has_places_section)
		{
			result.drops_places = true;
			result.errors.emplace_back(drops_places_sentence);
			return result;
		}

		// 2. Validate in memory. The file is never where a bad document is
		// discovered, because a single error anywhere in the manifest disables
		// reconciliation for every category — a broken manifest is a silently
		// disabled takedown.
		//
		// The migration alone may keep errors the file on disk already has
		// (an image's file gone by hand, a duplicated album row): refusing
		// them would leave the manifest unmigrated at every start, and an
		// unmigrated manifest draws no image anywhere. It adds no invalidity
		// of its own, and the scan drops the bad entry and reports it as it
		// always has. An error the file does not have is still refused.
		const auto beyond_on_disk = [&](std::vector<std::string> errors) {
			if(mode == save_mode::alt_migration)
			{
				errors = errors_not_in(std::move(errors), on_disk_errors);
			}
			return errors;
		};
		manifest_document accepted;
		result.errors = beyond_on_disk(validate_manifest(candidate, m_media_dir, accepted));
		if(!result.errors.empty())
		{
			return result;
		}

		const auto text = serialise_manifest(candidate);

		// Belt and braces, and cheap: re-parse and re-validate what is about
		// to be written. validate_manifest above saw the in-memory candidate;
		// this sees the actual bytes serialise_manifest produced from it. A
		// serialiser bug that dropped a field (emitting valid JSON with, say,
		// an entry's file or a place's alt text silently blanked) would pass a
		// re-parse but not a re-validate, and would otherwise be discovered by
		// the next server start rather than here. It is no net for an image's
		// own alt or credit: an image needs none, so a blanked one validates.
		auto round_trip = parse_manifest(text, "the manifest about to be written");
		if(!round_trip.errors.empty())
		{
			result.errors = std::move(round_trip.errors);
			return result;
		}

		manifest_document round_trip_accepted;
		auto              round_trip_errors =
		  beyond_on_disk(validate_manifest(round_trip.document, m_media_dir, round_trip_accepted));
		if(!round_trip_errors.empty())
		{
			result.errors = std::move(round_trip_errors);
			return result;
		}

		// 3. Back up.
		if(exists)
		{
			// The bool return is true only when create_directories actually
			// made a new directory, which is the one time this sets a mode:
			// a directory a save finds already sitting there — including one
			// left over from before this guard existed — is left at whatever
			// permission it already has rather than being silently rewritten
			// underneath whoever set it. This directory holds a full copy of
			// every manifest this store has ever had — every staff email,
			// every alumni entry — so a freshly created one gets the same
			// private mode as the manifest itself, not whatever the umask
			// hands create_directories.
			const bool created_backups_dir = std::filesystem::create_directories(backups_dir(), ec);
			if(ec)
			{
				result.errors.push_back("Could not create " + backups_dir().string() + ": " + ec.message() +
				                        ". Nothing was written.");
				return result;
			}
			if(created_backups_dir)
			{
				std::filesystem::permissions(backups_dir(), std::filesystem::perms::owner_all,
				                             std::filesystem::perm_options::replace, ec);
				if(ec)
				{
					result.errors.push_back("Could not set permissions on " + backups_dir().string() + ": " +
					                        ec.message() + ". Nothing was written.");
					return result;
				}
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
		//
		// A no-op in production; see the declaration for why this exists.
		after_write_before_rescan();
		if(rescan == rescan_after::skip)
		{
			// The caller saves again at once and that save rescans (an
			// upload's pending entry, flipped by finish_pending_upload).
			result.ok = true;
			return result;
		}
		result.rescan = scan(m_db, m_media_dir);

		// The text just written passed validate_manifest twice above — once
		// against the in-memory candidate, once against the round trip
		// through serialise_manifest/parse_manifest — so in the overwhelming
		// common case this rescan of the very file just written comes back
		// clean too. But it is NOT an invariant: asset validation calls
		// std::filesystem::exists() on media/img/, and nothing holds a lock
		// on that directory between the checks above and this rescan a
		// moment later — a concurrent hand-edit removing an image, or an
		// operator cleaning up a stray file, lands in that exact window and
		// this rescan's OWN validate_manifest call disagrees with what steps
		// 2/3 already accepted. That is reachable in production, not merely
		// hypothetical: it was reproduced by having a background writer
		// remove and recreate one referenced image repeatedly, which tripped
		// this after eleven ordinary saves.
		//
		// The write already happened (step 4, above, unconditionally) and is
		// never undone here — undoing it would mean silently reverting a
		// save the caller was told succeeded. So this is reported, not
		// thrown: an uncaught exception from inside a Wt event handler is
		// caught only by main.cpp's top-level handler and surfaces as a
		// generic 500, exactly the "not fail closed, fail crash" outcome
		// backups_dir_is_empty()'s own comment above warns against — and
		// unlike that comment's case, throwing here would happen AFTER the
		// write, so the 500 would hide a takedown that took effect in the
		// manifest but never reached the derived database, with no message
		// and no chance for the caller to skip anything that depends on
		// reconciliation having actually run (people_editor's
		// purge_backups(), for one).
		result.rescan_incomplete = result.rescan.reconciliation_skipped;

		result.ok = true;
		return result;
	}

	int manifest_writer::purge_backups()
	{
		// Under the same lock as save(): a purge running concurrently with a
		// save could otherwise remove the backup that save just took, leaving
		// the takedown's own rollback behind and nothing else.
		const std::lock_guard<std::recursive_mutex> guard{m_write_lock};

		std::error_code ec;
		if(!std::filesystem::exists(backups_dir(), ec) || ec)
		{
			return 0;
		}

		int removed = 0;
		// Collected first, removed afterwards: mutating a directory while
		// iterating it is undefined, and a takedown is not the place to find
		// that out.
		std::vector<std::filesystem::path> doomed;

		// Not a range-for: its implicit operator++() is a different member
		// from directory_iterator::increment(error_code&), and does not
		// take the error_code the constructor below does. A readdir()
		// failure partway through the scan (the directory removed
		// concurrently, a transient IO error) would throw filesystem_error
		// uncaught through the range-for form — precisely the "abort
		// mid-loop, directory left in an unknown state" failure this method
		// exists to avoid. The explicit form below routes that failure
		// through increment(ec) instead, where it can be checked rather
		// than crash. Someone will be tempted to fold this back into a
		// range-for because it reads better; don't.
		std::filesystem::directory_iterator it{backups_dir(), ec};
		if(ec)
		{
			return 0;
		}
		const std::filesystem::directory_iterator end;
		while(it != end)
		{
			std::error_code status_error;
			if(it->is_regular_file(status_error) && !status_error)
			{
				doomed.push_back(it->path());
			}
			it.increment(ec);
			if(ec)
			{
				// Traversal failed partway through the scan. What was
				// collected before the failure is still deleted below, so
				// the returned count will be short of the directory's true
				// backup count rather than wrong in the other direction —
				// but that shortfall is exactly what backups_dir_is_empty()
				// exists to catch: a caller relying on this count alone
				// would not learn the purge did not finish, but a caller
				// that checks backups_dir_is_empty() afterward will.
				break;
			}
		}

		for(const auto& path: doomed)
		{
			std::error_code remove_error;
			if(std::filesystem::remove(path, remove_error) && !remove_error)
			{
				++removed;
			}
		}
		return removed;
	}

	bool manifest_writer::backups_dir_is_empty() const
	{
		// Under the same lock as save()/purge_backups(): otherwise a save
		// running concurrently could create a fresh backup between
		// purge_backups() returning and this reading the directory, and the
		// answer would be stale before the caller even acted on it.
		const std::lock_guard<std::recursive_mutex> guard{m_write_lock};

		std::error_code ec;
		const bool      exists = std::filesystem::exists(backups_dir(), ec);
		if(ec)
		{
			// Could not even determine whether the directory exists. Fail
			// closed: "I could not tell" and "there is still a backup" must
			// give the same answer, because the takedown flow acting on
			// this must err toward reporting the purge incomplete.
			return false;
		}
		if(!exists)
		{
			return true;
		}

		// Not a range-for, for the same reason as purge_backups(): its
		// implicit operator++() throws filesystem_error on a readdir()
		// failure partway through the scan, where increment(ec) does not.
		// An uncaught throw here would be caught only by main.cpp's
		// top-level handler and surface as a generic error page — which is
		// not "fail closed", it is fail-crash, and it would answer neither
		// "empty" nor "not empty" to the takedown flow that needs one.
		// Don't fold this back into a range-for.
		std::filesystem::directory_iterator it{backups_dir(), ec};
		if(ec)
		{
			return false;
		}
		const std::filesystem::directory_iterator end;
		while(it != end)
		{
			std::error_code status_error;
			if(it->is_regular_file(status_error) || status_error)
			{
				// Either a real backup is still there, or its type could not
				// be determined — the same fail-closed reasoning as above:
				// an entry this method cannot rule out as harmless is not
				// grounds to report the directory empty.
				return false;
			}
			it.increment(ec);
			if(ec)
			{
				// Traversal failed partway through the scan — fail closed:
				// we cannot claim the directory is empty when we could not
				// finish reading it.
				return false;
			}
		}
		return true;
	}
} // namespace media
