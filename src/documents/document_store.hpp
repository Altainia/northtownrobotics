#pragma once

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include "documents/document.hpp"
#include "documents/document_db.hpp"

// A document's row and its file together. Files live in media/documents/,
// outside git like the rest of media/, created on first upload and stored
// byte for byte under a neutral name, "<id>.<kind>", never the uploaded name
// (which only the row keeps, as display_name). Nothing under
// media/documents/ is a site image: no manifest, picker, tray, worklist,
// /unlisted/, History or export reads it.
namespace documents
{
	inline constexpr std::string_view documents_dirname = "documents";

	struct accepted_document
	{
		std::string kind;
		std::string bytes;
		std::string display_name;
	};

	// Sniff first (media::sniff): an image of any name is its image kind, and
	// its bytes are kept exactly as given (no prepare_upload, no
	// strip_metadata: a photo keeps its Exif). A name claiming jpg, jpeg,
	// png, webp or svg that does not sniff as an image is refused ("That file
	// is named as an image but is not one."); anything else is accepted by
	// its extension on media::file_kinds, or refused with the type sentence.
	// display_name is the client name's last path component.
	std::expected<accepted_document, std::string> accept_document(std::string_view client_filename,
	                                                              std::string_view bytes);

	// One transaction under the write lock: the row is inserted, then
	// media/documents/<id>.<kind> is written to a temporary and renamed, then
	// the row is committed, so no row is ever visible without its file. A
	// file that cannot be written rolls the row back; a commit that fails
	// after the file was placed removes the file. Every failure to add (a
	// Wt::Dbo::Exception, the lock not had within db::busy_timeout_ms among
	// them) answers file_failed, never busy, so an uploader always reads
	// "nothing was added". The fields' own refusals answer as they are.
	// Never throws.
	std::expected<long long, document_error> add_document(document_db&                 db,
	                                                      const std::filesystem::path& media_dir,
	                                                      const new_document&          doc,
	                                                      const accepted_document&     accepted);

	// Under the write lock: find the row, remove its file (contained by
	// media::resolve_within; a missing file is fine), delete the row. A lock
	// not had within db::busy_timeout_ms (or any Wt::Dbo::Exception) answers
	// busy with the row and the file kept. Never throws.
	std::expected<void, document_error> remove_document(document_db&                 db,
	                                                    const std::filesystem::path& media_dir,
	                                                    long long                    id);

	// media_dir/documents/<id>.<kind>. Lexical only: a path from outside goes
	// through media::resolve_within before anything is served or deleted.
	std::filesystem::path stored_path(const std::filesystem::path& media_dir, long long id, std::string_view kind);
} // namespace documents
