#pragma once

#include <filesystem>
#include <string>

#include "media/manifest_writer.hpp"
#include "media/tray_db.hpp"

namespace media
{
	// Publish's first step for one tray photo (drafts spec §3, §4): the photo
	// joins the image list under its own neutral key before any content
	// naming that key goes live, so a published page never points at a key
	// the list does not hold.
	//
	// Moves media/tray/<file> to media/pending/<file>, saves an entry naming
	// it with `alt_text` and `credit`, then publishes it to img/ and flips the
	// entry (media_store.hpp's steps 2 to 5, the sequence every upload runs).
	// Under the manifest's write hold throughout. The tray ROW is kept: the
	// publish deletes it only once the content naming the key is live, and
	// unlist_tray_photo (the undo) needs it to stay.
	//
	// "" on success. Refused, with nothing moved, when the row is no longer
	// in the tray, its file is missing, the key is already listed, the alt
	// text is empty, the manifest cannot be read or saved, or a file already
	// sits at img/<file> or pending/<file> (it would be overwritten). A
	// failure after the file moved puts it back in the tray first.
	std::string list_tray_photo(manifest_writer&             writer,
	                            const std::filesystem::path& media_dir,
	                            tray_db&                     tray,
	                            const tray_photo&            photo,
	                            const std::string&           alt_text,
	                            const std::string&           credit);

	// The exact inverse, for a publish whose content step failed: the file
	// goes back to media/tray/<file> (copied there before the entry goes, so
	// the entry never names a missing file), the entry is removed, then the
	// img/ copy is deleted. The tray row was never removed, so the photo is
	// back where it was. "" on success, including when the key is not listed.
	std::string unlist_tray_photo(manifest_writer&             writer,
	                              const std::filesystem::path& media_dir,
	                              const tray_photo&            photo);
} // namespace media
