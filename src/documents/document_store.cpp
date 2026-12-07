#include "document_store.hpp"

#include <Wt/Dbo/Exception.h>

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
		try
		{
			return db.insert_document(doc.fields, accepted.display_name, accepted.kind,
			                          static_cast<std::int64_t>(accepted.bytes.size()), doc.uploaded_by,
			                          [&](long long id) {
				                          std::error_code ec;
				                          std::filesystem::create_directories(media_dir / std::string{documents_dirname}, ec);
				                          const auto path = media::resolve_within(media_dir, documents_dirname,
				                                                                  relative_of(id, accepted.kind));
				                          if(ec || !path.has_value() || !write_file(*path, accepted.bytes))
				                          {
					                          std::cerr << "documents: writing the file for document " << id
					                                    << " failed\n";
					                          return false;
				                          }
				                          placed    = true;
				                          placed_at = *path;
				                          return true;
			                          });
		}
		catch(const Wt::Dbo::Exception& e)
		{
			// The lock not had within the busy timeout, or a failure otherwise;
			// the row was never committed. A file already placed for it is
			// removed, so nothing is left behind.
			std::cerr << "documents: adding a document failed: " << e.what() << "\n";
			if(placed)
			{
				std::error_code ec;
				std::filesystem::remove(placed_at, ec);
			}
			return std::unexpected{document_error::file_failed};
		}
	}

	std::expected<void, document_error> remove_document(document_db&                 db,
	                                                    const std::filesystem::path& media_dir,
	                                                    long long                    id)
	{
		try
		{
			return db.remove_after(id, [&](const document_entry& d) {
				if(!media::is_served_kind(d.kind))
				{
					// A kind that names no stored file: nothing on disk to remove.
					return true;
				}
				const auto path = media::resolve_within(media_dir, documents_dirname, relative_of(d.id, d.kind));
				if(!path.has_value())
				{
					// A symlinked documents/ pointing out of media/, or the like:
					// never delete through it. A missing directory resolves.
					return false;
				}
				std::error_code ec;
				std::filesystem::remove(*path, ec);
				return !ec;
			});
		}
		catch(const Wt::Dbo::Exception& e)
		{
			// Thrown before the file was touched, unless the row's delete
			// itself failed: then the row stays, naming a file that is gone,
			// and a second Delete drops it.
			std::cerr << "documents: removing document " << id << " failed: " << e.what() << "\n";
			return std::unexpected{document_error::busy};
		}
	}
} // namespace documents
