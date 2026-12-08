#include "document_store.hpp"

#include <array>
#include <atomic>
#include <fstream>
#include <iostream>
#include <system_error>

#include <unistd.h>

#include "media/file_types.hpp"
#include "media/resolve_within.hpp"
#include "media/upload_guard.hpp"
#include "text.hpp"

namespace documents
{
	namespace
	{
		constexpr std::string_view kind_of(media::image_kind k)
		{
			switch(k)
			{
			case media::image_kind::jpeg:
				return "jpeg";
			case media::image_kind::png:
				return "png";
			case media::image_kind::webp:
				return "webp";
			case media::image_kind::svg:
				return "svg";
			}
			return "";
		}

		std::string_view base_name(std::string_view client_filename)
		{
			const auto sep = client_filename.find_last_of("/\\");
			return sep == std::string_view::npos ? client_filename : client_filename.substr(sep + 1);
		}

		// The name's last extension is one an image is written with.
		bool named_as_image(std::string_view name)
		{
			const auto dot = name.find_last_of('.');
			if(dot == std::string_view::npos)
			{
				return false;
			}
			const auto ext = text::to_lower(name.substr(dot + 1));
			constexpr std::array<std::string_view, 5> image_extensions{"jpg", "jpeg", "png", "webp", "svg"};
			for(const auto e: image_extensions)
			{
				if(e == ext)
				{
					return true;
				}
			}
			return false;
		}

		std::string relative_of(long long id, std::string_view kind)
		{
			return std::string{documents_dirname} + "/" + std::to_string(id) + "." + std::string{kind};
		}

		// Writes `bytes` to `final_path` by a temporary in the same directory
		// and a rename, so the name never holds a partial file.
		bool write_file(const std::filesystem::path& final_path, const std::string& bytes)
		{
			static std::atomic<unsigned> serial{0};
			const auto                   temp = final_path.parent_path() / (".upload-" + std::to_string(::getpid()) +
			                                                                  "-" + std::to_string(serial++));
			std::error_code ec;
			{
				std::ofstream f{temp, std::ios::binary};
				f.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
				f.close();
				if(!f)
				{
					std::filesystem::remove(temp, ec);
					return false;
				}
			}
			std::filesystem::rename(temp, final_path, ec);
			if(ec)
			{
				std::filesystem::remove(temp, ec);
				return false;
			}
			return true;
		}
	} // namespace

	std::filesystem::path stored_path(const std::filesystem::path& media_dir, long long id, std::string_view kind)
	{
		return media_dir / std::string{documents_dirname} / (std::to_string(id) + "." + std::string{kind});
	}

	std::expected<accepted_document, std::string> accept_document(std::string_view client_filename,
	                                                              std::string_view bytes)
	{
		const auto name = base_name(client_filename);
		if(text::is_blank(name))
		{
			return std::unexpected{std::string{"Choose a file to upload."}};
		}
		accepted_document out{.kind = {}, .bytes = std::string{bytes}, .display_name = std::string{name}};
		if(const auto image = media::sniff(bytes))
		{
			out.kind = std::string{kind_of(*image)};
			return out;
		}
		if(named_as_image(name))
		{
			return std::unexpected{std::string{"That file is named as an image but is not one."}};
		}
		auto kind = media::file_kind_for_name(name);
		if(!kind)
		{
			return std::unexpected{std::string{"That file type is not accepted. Accepted: PDF, Word, Excel, PowerPoint, "
			                                   "CSV, text, STEP, STL, F3D and images (JPEG, PNG, WebP, SVG)."}};
		}
		out.kind = std::move(*kind);
		return out;
	}

	std::expected<long long, document_error> add_document(document_db&                 db,
	                                                      const std::filesystem::path& media_dir,
	                                                      const new_document&          doc,
	                                                      const accepted_document&     accepted)
	{
		// Only a kind the site serves ever names a stored file.
		if(!media::is_served_kind(accepted.kind))
		{
			return std::unexpected{document_error::file_failed};
		}
		bool                  placed = false;
		std::filesystem::path placed_at;
		const auto place_file = [&](long long id) {
			std::error_code ec;
			std::filesystem::create_directories(media_dir / std::string{documents_dirname}, ec);
			const auto path = media::resolve_within(media_dir, documents_dirname, relative_of(id, accepted.kind));
			if(ec || !path.has_value() || !write_file(*path, accepted.bytes))
			{
				std::cerr << "documents: writing the file for document " << id << " failed\n";
				return false;
			}
			placed    = true;
			placed_at = *path;
			return true;
		};
		auto added = db.insert_document(doc.fields, accepted.display_name, accepted.kind,
		                                static_cast<std::int64_t>(accepted.bytes.size()), doc.uploaded_by, place_file);
		if(added)
		{
			return added;
		}
		if(placed)
		{
			// The row was rolled back after its file was placed (the commit
			// not had): the file goes too, so nothing is left behind.
			std::error_code ec;
			std::filesystem::remove(placed_at, ec);
		}
		if(added.error() == document_error::busy || added.error() == document_error::failed)
		{
			// An uploader always reads "nothing was added".
			return std::unexpected{document_error::file_failed};
		}
		return added;
	}

	std::expected<void, document_error> remove_document(document_db&                 db,
	                                                    const std::filesystem::path& media_dir,
	                                                    long long                    id)
	{
		// The row first, committed, and the file after it: a commit that
		// fails leaves both, and a file that will not go leaves an orphan
		// nobody can reach (no row names it, nothing lists it), which is
		// logged, never a listed row pointing at nothing.
		const auto removed = db.remove_row(id);
		if(!removed)
		{
			return std::unexpected{removed.error()};
		}
		if(!media::is_served_kind(removed->kind))
		{
			// A kind that names no stored file: nothing on disk to remove.
			return {};
		}
		const auto relative = relative_of(removed->id, removed->kind);
		const auto path     = media::resolve_within(media_dir, documents_dirname, relative);
		if(!path.has_value())
		{
			// A symlinked documents/ pointing out of media/, or the like:
			// never delete through it. A file already gone resolves to
			// nothing too, so only say so when something is there.
			std::error_code ec;
			if(std::filesystem::exists(media_dir / relative, ec))
			{
				std::cerr << "documents: document " << id << " was removed but its file " << relative
				          << " was not: it is outside media/documents/\n";
			}
			return {};
		}
		std::error_code ec;
		std::filesystem::remove(*path, ec);
		if(ec)
		{
			std::cerr << "documents: document " << id << " was removed but its file " << relative
			          << " was not: " << ec.message() << "\n";
		}
		return {};
	}
} // namespace documents
