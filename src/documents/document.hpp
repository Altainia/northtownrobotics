#pragma once

#include <Wt/WDateTime.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "auth/role.hpp"
#include "auth/session_data.hpp"

// Team documents (spec 2026-12-07-team-documents-design.md): files a coach
// uploads under headings, each visible to a chosen set of roles. This header
// is the vocabulary: who may open a document, what a refusal says, and the
// shapes document_db and document_store trade in. No database here.
namespace documents
{
	// The roles a document is visible to, one bit per auth::role
	// (1 << int(role)): selected roles, not a hierarchy. Stored as one integer
	// column, so a document stays one row.
	using role_set = std::uint8_t;

	constexpr role_set role_bit(auth::role r)
	{
		return static_cast<role_set>(1U << static_cast<unsigned>(r));
	}

	// Every bit a role can set; anything above is not a role and is dropped.
	inline constexpr role_set all_roles_mask = 0x1F;

	// Signed in, and either holding administer_site (who sees every document)
	// or holding a role in `roles`. Every refusal is the ordinary 404 to the
	// caller, never a 403 or a sign-in prompt.
	bool may_open(const auth::session_data& s, role_set roles);

	// The plan's label for a role: "Students", "Parents", "Mentors",
	// "Coaches", "Admins".
	std::string_view audience_label(auth::role r);

	// "Visible to: Students and Parents": the role labels in the order
	// Students, Parents, Mentors, Coaches, Admins, through text::join_and.
	// Empty for an empty set, which no stored document has.
	std::string visible_to_line(role_set roles);

	// The kind of a document that is a link (spec 2026-12-17, links as team
	// documents): its address is document_entry::url and it has no stored
	// file. Not a media::file_kinds or image_file_kinds name, so
	// media::is_served_kind(link_kind) is false and /document/<id> never
	// serves one.
	inline constexpr std::string_view link_kind = "link";

	struct heading_entry
	{
		long long   id{0};
		std::string title;
		int         position{0};
	};

	struct document_entry
	{
		long long   id{0};
		long long   heading_id{0};
		std::string title;
		std::string description;
		// The uploaded file's name, kept only here: the download's suggested
		// name. The stored file is "<id>.<kind>", never this.
		std::string display_name;
		// A media::file_kinds or media::image_file_kinds name, or link_kind.
		std::string   kind;
		std::int64_t  size_bytes{0};
		role_set      roles{0};
		int           position{0};
		Wt::WDateTime uploaded_at;
		long long     uploaded_by{0};
		// When the document became highlighted, and when that ends (UTC);
		// invalid for unset: not highlighted, and highlighted indefinitely.
		// Whether it is highlighted now is documents::highlighted_now
		// (highlight.hpp), never these read alone.
		Wt::WDateTime highlighted_at;
		Wt::WDateTime highlight_until;
		// A link's address, in link_address_from's stored form; empty for a
		// file.
		std::string url;

		bool is_link() const { return kind == link_kind; }
	};

	// When a highlight reached one role ticked on its document, and who
	// caused it (a coach's highlight, or an edit ticking the role while
	// highlighted): what "highlighted since your last visit" is measured
	// against. One per document and role.
	struct highlight_role_entry
	{
		long long     document_id{0};
		auth::role    role{};
		Wt::WDateTime since;
		long long     by_user_id{0};
	};

	// "PDF, 820.0 KB": the type a member will open, and how large it is,
	// through the size rule every other file list on the site uses. The
	// members' page and the Site admin tab both print it.
	std::string type_and_size(const document_entry& d);

	// The line under a document's title: type_and_size for a file; for a
	// link, the host it goes to (links::host_for_display), or "Link" when
	// that is empty.
	std::string meta_line(const document_entry& d);

	enum class document_error
	{
		not_found,
		heading_not_found,
		heading_not_empty,
		empty_title,
		no_roles,
		// The database was held past db::busy_timeout_ms (at BEGIN or at
		// COMMIT): nothing changed. Never add_document's answer (that is
		// file_failed).
		busy,
		// The database failed some other way (logged): nothing changed. Never
		// add_document's answer either.
		failed,
		// A document could not be added (its file not written, or the
		// database failed): no row and no file were kept.
		file_failed,
		// A move checked against the lists it touches found one changed
		// since it was drawn: nothing moved.
		list_changed,
		// A link's address is not a web address in its stored form
		// (link_address_from): nothing written.
		bad_address,
	};

	// The plan's exact copy. empty_title is the document's ("Give the
	// document a title."); a heading's form says heading_sentence_for.
	std::string sentence_for(document_error e);
	// As sentence_for, but empty_title is "Give the heading a title.": the
	// sentence for add_heading's and rename_heading's refusals.
	std::string heading_sentence_for(document_error e);

	// A heading's list as drawn, for a move checked against it: its
	// documents' ids in order, "5,6" ("" for none). Written on each heading
	// of /admin/documents and sent back with a drag's drop. The headings' own
	// order is stamped the same way. list_order::list_stamp (list_placement.hpp), the
	// one spelling of a list as drawn.
	std::string list_stamp(const std::vector<long long>& ids);

	// What a move expects of the lists it touches: the moved document's own
	// heading's stamp and the target heading's (the same for a move within
	// one heading).
	struct list_stamps
	{
		std::string source;
		std::string target;
	};

	struct document_fields
	{
		long long   heading_id{0};
		std::string title;
		std::string description;
		role_set    roles{0};
		// A link's address, in link_address_from's stored form (the form
		// completes and checks it first). Ignored for a file.
		std::string url;
	};

	struct new_document
	{
		document_fields fields;
		std::string     client_filename;
		long long       uploaded_by{0};
	};

	enum class move
	{
		up,
		down,
	};
} // namespace documents
