#include "media_store.hpp"

#include <algorithm>
#include <fstream>
#include <set>
#include <string>
#include <system_error>

#include "image_shrink.hpp"
#include "small_copy.hpp"
#include "text.hpp"
#include "upload_guard.hpp"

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

		// media::sniff on the file's first bytes, which is all it reads.
		bool starts_like_an_image(const std::filesystem::path& file)
		{
			std::ifstream in{file, std::ios::binary};
			std::string head(sniff_prefix_bytes, '\0');
			in.read(head.data(), static_cast<std::streamsize>(head.size()));
			head.resize(static_cast<std::size_t>(in.gcount()));
			return sniff(head).has_value();
		}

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

		// Why an unfinished upload cannot be finished while load() reports
		// errors. A parse failure means the file could not be read; a
		// validation error elsewhere means the writer refuses every save,
		// the flip in step 4 included, until that entry is fixed. Key-free.
		std::string unfinished_blocked_message(const loaded_manifest& loaded)
		{
			return loaded.parse_failed
			         ? "An unfinished upload could not be finished: the media manifest could not be read."
			         : "An unfinished upload could not be finished: the image list has errors, and no change "
			           "to it can be saved until they are fixed on the Media screen.";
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
		if(!is_store_relative_path(relative_path))
		{
			return std::nullopt;
		}
		return media_dir / relative_path;
	}

	std::string finish_pending_upload(manifest_writer&             writer,
	                                  const std::filesystem::path& media_dir,
	                                  const std::string&           key)
	{
		for(int attempt = 0; attempt < flip_attempts; ++attempt)
		{
			// From the load to the save, so another CMS save cannot spend an
			// attempt; a hand edit still can. See hold_writes.
			const auto held   = writer.hold_writes();
			auto       loaded = writer.load();
			if(!loaded.errors.empty())
			{
				return unfinished_blocked_message(loaded);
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

			// Its smaller copy, before the flip whose rescan records it. Not
			// fatal: without one the image is listed and drawn all the same.
			refresh_small_copy(media_dir, published_relative, loaded.document, key);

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


	namespace
	{
		// "img/<rest>" for "pending/<rest>": where an unfinished upload's
		// file is published (step 3), and so a name that entry owns too.
		std::optional<std::string> published_name_of(const std::string& path)
		{
			if(!is_pending_path(path))
			{
				return std::nullopt;
			}
			return std::string{img_prefix} + path.substr(pending_prefix.size());
		}

		// The one comparison behind entry_naming and path_named_by_other_entry:
		// by spelling, as an unfinished upload's published copy, and as the
		// canonical file each resolves to. `except_key` (when set) is skipped.
		std::optional<std::string> entry_naming_except(const manifest_document&     doc,
		                                               const std::filesystem::path& media_dir,
		                                               const std::string&           relative,
		                                               const std::string*           except_key)
		{
			std::error_code ec;
			const auto      canonical_root = std::filesystem::weakly_canonical(media_dir, ec);
			std::error_code candidate_error;
			const auto      candidate = std::filesystem::weakly_canonical(canonical_root / relative, candidate_error);
			const auto      same_file = [&](const std::string& named_relative)
			{
				if(ec || candidate_error)
				{
					return false;
				}
				std::error_code entry_error;
				const auto      named = std::filesystem::weakly_canonical(canonical_root / named_relative, entry_error);
				return !entry_error && named == candidate;
			};
			for(const auto& asset: doc.assets)
			{
				if(except_key != nullptr && asset.key == *except_key)
				{
					continue;
				}
				if(asset.path == relative || same_file(asset.path))
				{
					return asset.key;
				}
				if(const auto published = published_name_of(asset.path);
				   published.has_value() && (*published == relative || same_file(*published)))
				{
					return asset.key;
				}
			}
			return std::nullopt;
		}
	} // namespace

	std::optional<std::string> entry_naming(const manifest_document&     doc,
	                                        const std::filesystem::path& media_dir,
	                                        const std::string&           relative)
	{
		return entry_naming_except(doc, media_dir, relative, nullptr);
	}

	std::vector<std::string> finish_pending_uploads(manifest_writer& writer, const std::filesystem::path& media_dir)
	{
		const auto loaded = writer.load();
		if(loaded.parse_failed)
		{
			return {"Unfinished uploads could not be checked: the media manifest could not be read."};
		}
		if(!loaded.errors.empty())
		{
			// The document is whole, so whether any upload is pending is
			// known. None pending is nothing to finish and nothing to say.
			// Said ONCE however many are pending: it is one obstacle, and the
			// dashboard joins these into one status message.
			const bool pending = std::ranges::any_of(loaded.document.assets, [](const asset_entry& a)
			                                         { return is_pending_path(a.path); });
			return pending ? std::vector<std::string>{unfinished_blocked_message(loaded)}
			               : std::vector<std::string>{};
		}

		std::vector<std::string> errors;
		for(const auto& asset: loaded.document.assets)
		{
			if(!is_pending_path(asset.path))
			{
				continue;
			}
			// Key-free messages, so two uploads failing for one reason give
			// the same sentence; it is said once.
			if(auto error = finish_pending_upload(writer, media_dir, asset.key);
			   !error.empty() && std::ranges::find(errors, error) == errors.end())
			{
				errors.push_back(std::move(error));
			}
		}
		return errors;
	}

	std::string refresh_small_copy(const std::filesystem::path& media_dir,
	                               const std::string&           relative,
	                               const manifest_document&     doc,
	                               const std::string&           except_key)
	{
		const auto copy_relative = small_copy_path(relative);
		const auto original      = store_file(media_dir, relative);
		if(!copy_relative.has_value() || !original.has_value() ||
		   path_named_by_other_entry(doc, media_dir, *copy_relative, except_key))
		{
			return {};
		}
		const auto copy  = media_dir / *copy_relative;
		const auto bytes = text::read_file(*original);
		if(!bytes.has_value())
		{
			return "An image's smaller copy could not be made: the image could not be read.";
		}
		const auto size = image_size(*bytes);
		if(!size.has_value() || !wants_small_copy(size->width, size->height))
		{
			std::error_code ignored;
			std::filesystem::remove(copy, ignored);
			return {};
		}
		const auto made = make_small_copy(*bytes);
		if(!made.error.empty())
		{
			return "An image's smaller copy could not be made: the image could not be resized.";
		}

		std::error_code ec;
		const auto      staging = media_dir / pending_dirname;
		std::filesystem::create_directories(staging, ec);
		auto temporary = staging / copy.filename();
		temporary += ".copying";
		const auto failed = [&]
		{
			std::error_code ignored;
			std::filesystem::remove(temporary, ignored);
			return std::string{"An image's smaller copy could not be written."};
		};
		if(ec)
		{
			return failed();
		}
		{
			std::ofstream out{temporary, std::ios::binary | std::ios::trunc};
			out.write(made.bytes.data(), static_cast<std::streamsize>(made.bytes.size()));
			out.close();
			if(!out)
			{
				return failed();
			}
		}
		std::filesystem::rename(temporary, copy, ec);
		if(ec)
		{
			return failed();
		}
		return {};
	}

	void remove_small_copy(const std::filesystem::path& media_dir,
	                       const std::string&           relative,
	                       const manifest_document&     doc,
	                       const std::string&           except_key)
	{
		if(const auto copy = small_copy_path(relative);
		   copy.has_value() && !path_named_by_other_entry(doc, media_dir, *copy, except_key))
		{
			std::error_code ignored;
			std::filesystem::remove(media_dir / *copy, ignored);
		}
	}

	size_fill_in fill_in_image_sizes(manifest_writer& writer, const std::filesystem::path& media_dir)
	{
		size_fill_in out;
		// From the load to the save, as every CMS change (hold_writes).
		const auto held   = writer.hold_writes();
		auto       loaded = writer.load();
		if(!loaded.exists)
		{
			return out;
		}
		if(!loaded.errors.empty())
		{
			out.errors.push_back(loaded.parse_failed
			                       ? "Image sizes were not filled in: the media manifest could not be read."
			                       : "Image sizes were not filled in: the image list has errors.");
			return out;
		}
		for(auto& asset: loaded.document.assets)
		{
			if((asset.width > 0 && asset.height > 0) || is_pending_path(asset.path))
			{
				continue;
			}
			const auto file = store_file(media_dir, asset.path);
			if(!file.has_value())
			{
				continue;
			}
			const auto bytes = text::read_file(*file);
			if(!bytes.has_value())
			{
				continue;
			}
			if(const auto size = image_size(*bytes); size.has_value())
			{
				asset.width  = size->width;
				asset.height = size->height;
				++out.filled;
			}
		}
		// Every listed image's missing copy, and a stale one beside an image
		// that is no longer larger than the copy (never offered, but on the
		// web all the same), before the save (or the rescan) that records
		// it. refresh_small_copy decides from the file and leaves a path
		// another entry names alone. One reason said once, as the sizes' are.
		int removed = 0;
		for(const auto& asset: loaded.document.assets)
		{
			const auto copy = small_copy_path(asset.path);
			std::error_code ec;
			if(!copy.has_value())
			{
				continue;
			}
			const bool had = std::filesystem::exists(media_dir / *copy, ec);
			if(had == wants_small_copy(asset.width, asset.height))
			{
				continue;
			}
			if(auto error = refresh_small_copy(media_dir, asset.path, loaded.document, asset.key); !error.empty())
			{
				if(std::ranges::find(out.errors, error) == out.errors.end())
				{
					out.errors.push_back(std::move(error));
				}
				continue;
			}
			const bool has = std::filesystem::exists(media_dir / *copy, ec);
			if(!had && has)
			{
				++out.copies;
			}
			else if(had && !has)
			{
				++removed;
			}
		}
		const bool copies_changed = out.copies > 0 || removed > 0;
		if(out.filled == 0)
		{
			if(copies_changed)
			{
				writer.rescan();
			}
			return out;
		}
		const auto saved = writer.save(loaded.document, loaded.on_disk_text);
		if(!saved.ok)
		{
			out.errors.push_back("Image sizes were not filled in: the image list refused the change (" +
			                     std::to_string(saved.errors.size()) + " problem(s)). It is tried again at the next "
			                     "start.");
			out.filled = 0;
			// The copies are on disk (or gone) all the same: recorded now,
			// not only at the next save.
			if(copies_changed)
			{
				writer.rescan();
			}
		}
		return out;
	}

	bool path_named_by_other_entry(const manifest_document&     doc,
	                               const std::filesystem::path& media_dir,
	                               const std::string&           relative_path,
	                               const std::string&           except_key)
	{
		return entry_naming_except(doc, media_dir, relative_path, except_key.empty() ? nullptr : &except_key)
		  .has_value();
	}

	std::vector<unlisted_file> find_unlisted_files(const manifest_document&     doc,
	                                               const std::filesystem::path& media_dir)
	{
		std::set<std::string> named;
		for(const auto& asset: doc.assets)
		{
			named.insert(asset.path);
			// An unfinished upload interrupted between steps 3 and 4 has its
			// published copy in img/ already. That copy is the entry's, not
			// an unlisted file, and is never offered for Delete.
			if(auto published = published_name_of(asset.path); published.has_value())
			{
				named.insert(std::move(*published));
			}
		}

		std::vector<unlisted_file> unlisted;
		for(const auto directory: {std::string_view{"img"}, pending_dirname})
		{
			const auto root = media_dir / directory;

			std::error_code ec;
			if(!std::filesystem::is_directory(root, ec) || ec)
			{
				continue;
			}

			// Not a range-for: its implicit operator++() is a DIFFERENT
			// member from recursive_directory_iterator::increment(error_code&)
			// and throws filesystem_error where increment(ec) does not — on a
			// readdir() failure partway through (the directory removed
			// concurrently, a transient IO error). The dashboard wraps its
			// whole gather in one catch, so a throw here would not take the
			// server down; it would blank every count on the dashboard and
			// blame the site's CONTENT for a failure reading media/. The
			// tempting tidy-up back to a range-for is exactly that bug.
			std::filesystem::recursive_directory_iterator it{root, ec};
			if(ec)
			{
				continue;
			}
			const std::filesystem::recursive_directory_iterator end;
			while(it != end)
			{
				// The non-throwing overload, for the same reason.
				std::error_code status_error;
				if(it->is_regular_file(status_error) && !status_error)
				{
					// Lexical, never std::filesystem::relative: that one
					// canonicalises both paths, so an img/ that is a symlink
					// to another disk came out as "../<elsewhere>/img/x.png",
					// matched no entry, and listed every file there as
					// unlisted — a list a coach is offered Delete on. The
					// iterator's paths are media_dir joined with what it
					// found, so the lexical answer is the right one.
					const auto relative = it->path().lexically_relative(media_dir).generic_string();
					// An image's smaller copy belongs to it: listed or not,
					// the image is the row (and its delete takes the copy).
					// Only a copy whose image is gone is a file of its own.
					const auto original = original_of_small_copy(relative);
					std::error_code original_error;
					const bool      a_copy =
					  original.has_value() && std::filesystem::exists(media_dir / *original, original_error);
					if(!relative.empty() && !named.contains(relative) && !a_copy)
					{
						std::error_code size_error;
						std::error_code time_error;
						const auto      size     = it->file_size(size_error);
						const auto      modified = it->last_write_time(time_error);
						unlisted.push_back({
						  .relative_path = relative,
						  .size          = size_error ? 0 : size,
						  .modified      = time_error ? std::filesystem::file_time_type{} : modified,
						  .is_image      = starts_like_an_image(it->path()),
						});
					}
				}

				it.increment(ec);
				if(ec)
				{
					break;
				}
			}
		}

		std::ranges::sort(unlisted, {}, &unlisted_file::relative_path);
		return unlisted;
	}
} // namespace media
