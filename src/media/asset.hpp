#pragma once

#include <Wt/Dbo/Dbo.h>
#include <Wt/Dbo/WtSqlTraits.h>

#include <string>

#include "place.hpp"

struct asset_entry
{
	long long   id{0};
	std::string key;
	std::string path;
	// Read-only, for the alt-text-per-use migration: an old manifest's image
	// carried one description for every place it was shown, and the migration
	// copies it onto each of them. parse_manifest reads them; nothing requires
	// them, and serialise_manifest writes them back only while the manifest
	// is unmigrated (no "places"). The words a page draws are the place's
	// (media::place_words).
	std::string alt_text;
	std::string credit;
	int         width{0};
	int         height{0};
	// The database's alone, never the manifest's: whether the scan found the
	// image's smaller copy (media/small_copy.hpp) on disk, so a gallery offers
	// it in a srcset only when it is there to serve.
	bool        small_copy{false};
};

struct asset_record
{
	std::string key;
	std::string path;
	// Mirrors asset_entry's read-only alt_text until the migration has run;
	// nothing checks it.
	std::string alt_text;
	std::string credit;
	int         width{0};
	int         height{0};
	// Added by the media domain's version 4 migration (media_db.cpp).
	bool        small_copy{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, key, "key");
		Wt::Dbo::field(a, path, "path");
		Wt::Dbo::field(a, alt_text, "alt_text");
		Wt::Dbo::field(a, credit, "credit");
		Wt::Dbo::field(a, width, "width");
		Wt::Dbo::field(a, height, "height");
		Wt::Dbo::field(a, small_copy, "small_copy");
	}
};

struct media_item_entry
{
	long long   id{0};
	int         year{0};
	std::string album;
	std::string caption;
	std::string asset_key;
	int         ordinal{0};
	// This photo's words in this album: the place is the album entry.
	media::place_words words;
};

// The three columns a place's words take, on every record that is a place.
// Added by the media domain's version 3 migration (media_db.cpp).
template<class Action>
void persist_words(Action& a, std::string& alt_text, std::string& credit, bool& decorative)
{
	Wt::Dbo::field(a, alt_text, "alt_text");
	Wt::Dbo::field(a, credit, "credit");
	Wt::Dbo::field(a, decorative, "decorative");
}

struct media_item_record
{
	int         year{0};
	std::string album;
	std::string caption;
	std::string asset_key;
	int         ordinal{0};
	std::string alt_text;
	std::string credit;
	bool        decorative{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, year, "year");
		Wt::Dbo::field(a, album, "album");
		Wt::Dbo::field(a, caption, "caption");
		Wt::Dbo::field(a, asset_key, "asset_key");
		Wt::Dbo::field(a, ordinal, "ordinal");
		persist_words(a, alt_text, credit, decorative);
	}
};

// Alumni name real people. This is tier 2 for the same reason student
// photographs are: it never enters version history.
struct alumni_entry
{
	long long   id{0};
	std::string name;
	int         grad_year{0};
	std::string team_role;
	std::string note;
	std::string asset_key;
	bool        published{false};
	// The words for this alumnus's photo.
	media::place_words words;
};

struct alumni_record
{
	std::string name;
	int         grad_year{0};
	std::string team_role;
	std::string note;
	std::string asset_key;
	bool        published{false};
	std::string alt_text;
	std::string credit;
	bool        decorative{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, grad_year, "grad_year");
		Wt::Dbo::field(a, team_role, "team_role");
		Wt::Dbo::field(a, note, "note");
		Wt::Dbo::field(a, asset_key, "asset_key");
		Wt::Dbo::field(a, published, "published");
		persist_words(a, alt_text, credit, decorative);
	}
};

// Staff arrived here the same way alumni did: Task 14 transcribed two coaches'
// names and school email addresses straight into tier 1. That put two real
// people's names and work addresses permanently into history, so staff get
// exactly the alumni treatment instead.
struct staff_entry
{
	long long   id{0};
	std::string name;
	std::string role;
	std::string email;
	int         ordinal{0};
	bool        published{false};
	// The coach's photo, like an alumni entry's; empty means no photo.
	std::string asset_key;
	// The words for that photo.
	media::place_words words;
};

struct staff_record
{
	std::string name;
	std::string role;
	std::string email;
	int         ordinal{0};
	bool        published{false};
	// Added by the media domain's version 2 migration (media_db.cpp).
	std::string asset_key;
	std::string alt_text;
	std::string credit;
	bool        decorative{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, name, "name");
		Wt::Dbo::field(a, role, "role");
		Wt::Dbo::field(a, email, "email");
		Wt::Dbo::field(a, ordinal, "ordinal");
		Wt::Dbo::field(a, published, "published");
		Wt::Dbo::field(a, asset_key, "asset_key");
		persist_words(a, alt_text, credit, decorative);
	}
};

// A content place's words (media::place_entry), keyed by its spelling,
// "section:12". Created by the media domain's version 3 migration.
struct place_record
{
	std::string place;
	std::string image_key;
	std::string alt_text;
	std::string credit;
	bool        decorative{false};

	template<class Action>
	void persist(Action& a)
	{
		Wt::Dbo::field(a, place, "place");
		Wt::Dbo::field(a, image_key, "image_key");
		persist_words(a, alt_text, credit, decorative);
	}
};
