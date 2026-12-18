#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

#include "auth/capability.hpp"
#include "auth/role.hpp"
#include "auth/session_data.hpp"
#include "documents/document.hpp"
#include "documents/document_db.hpp"
#include "documents/document_resource.hpp"
#include "documents/document_store.hpp"
#include "media/download_headers.hpp"
#include "media/file_types.hpp"
#include "temp_path.hpp"

// /document/<id>: the decision is document_resource::answer, which takes the
// session handleRequest read from the cookie and returns the whole reply
// (status, headers, type, and either the refusal's body or the open file);
// handleRequest only reads the cookie and writes the reply out, because
// Wt::Http::Response cannot be constructed here (see
// attachment_resource::hardened_headers). e2e drives the real route in the
// documents specs.

namespace
{
	auth::session_data signed_in_as(auth::role r, long long user_id = 5)
	{
		auth::session_data s;
		s.logged_in    = true;
		s.user_id      = user_id;
		s.user_role    = r;
		s.capabilities = auth::capabilities_for(r);
		return s;
	}

	constexpr auto parents  = documents::role_bit(auth::role::parent);
	constexpr auto students = documents::role_bit(auth::role::student);

	// A permission slip with bytes no text tool would keep as they are.
	const std::string slip_bytes = std::string{"%PDF-1.7\r\n\0\x01\xFF binary tail", 26};

	struct env
	{
		std::filesystem::path  root;
		std::string            db_path;
		documents::document_db db;
		long long              heading{0};
		long long              slip{0};

		explicit env(const std::string& stem):
		  root{test_support::unique_temp_path(stem)}, db_path{root.string() + ".sqlite3"}, db{db_path}
		{
			std::filesystem::create_directories(root);
			heading = *db.add_heading("Forms");
			slip    = add("Field trip", "Permiso de excursión.pdf", slip_bytes, parents);
		}

		long long add(const std::string& title, const std::string& filename, const std::string& bytes,
		              documents::role_set roles)
		{
			const auto accepted = documents::accept_document(filename, bytes);
			REQUIRE(accepted.has_value());
			const auto id = documents::add_document(
			  db, root,
			  {.fields          = {.heading_id = heading, .title = title, .description = "", .roles = roles},
			   .client_filename = filename,
			   .uploaded_by     = 1},
			  *accepted);
			REQUIRE(id.has_value());
			return *id;
		}

		document_resource::reply answer(const auth::session_data& s, const std::string& path) const
		{
			return document_resource::answer(s, root, db_path, path);
		}
	};

	std::string header(const document_resource::reply& r, const std::string& name)
	{
		for(const auto& [key, value]: r.headers)
		{
			if(key == name)
			{
				return value;
			}
		}
		return "(absent)";
	}

	std::string body_of(document_resource::reply& r)
	{
		if(!r.file.has_value())
		{
			return r.body;
		}
		return {std::istreambuf_iterator<char>{*r.file}, std::istreambuf_iterator<char>{}};
	}

	// Everything a client could compare between two refusals.
	void check_same_refusal(document_resource::reply& a, document_resource::reply& b)
	{
		CHECK(a.status == 404);
		CHECK(a.status == b.status);
		CHECK(a.mime == b.mime);
		CHECK(a.headers == b.headers);
		CHECK_FALSE(a.file.has_value());
		CHECK_FALSE(b.file.has_value());
		CHECK(body_of(a) == body_of(b));
	}

	std::string path_of(long long id)
	{
		return "/" + std::to_string(id);
	}
} // namespace

TEST_CASE("parse_document_id takes digits only, with or without one leading slash", "[document_resource]")
{
	CHECK(document_resource::parse_document_id("/12") == 12);
	CHECK(document_resource::parse_document_id("12") == 12);

	for(const std::string bad: {"", "/", "/0", "/-1", "/12/x", "/12.pdf", "/1e3", "/12%00", "//12", "/012", "/ 12",
	                            "/12 ", "/99999999999999999999999"})
	{
		INFO(bad);
		CHECK_FALSE(document_resource::parse_document_id(bad).has_value());
	}
	// A decoded %00: pathInfo() is already percent-decoded.
	CHECK_FALSE(document_resource::parse_document_id(std::string{"/12\0", 4}).has_value());
}

TEST_CASE("signed out is the ordinary 404, with the hardened headers", "[document_resource]")
{
	env  e{"ntr-docres-signed-out"};
	auto r = e.answer(auth::session_data{}, path_of(e.slip));
	CHECK(r.status == 404);
	CHECK_FALSE(r.file.has_value());
	CHECK(header(r, "Content-Security-Policy") == "default-src 'none'; style-src 'unsafe-inline'; sandbox");
	CHECK(header(r, "X-Content-Type-Options") == "nosniff");
	CHECK(header(r, "Cache-Control") == "no-store, private");
	CHECK(header(r, "Content-Disposition") == "(absent)");
}

TEST_CASE("a parent downloads a parents' document: its bytes, type, name and headers", "[document_resource]")
{
	env  e{"ntr-docres-parent"};
	auto r = e.answer(signed_in_as(auth::role::parent), path_of(e.slip));
	REQUIRE(r.status == 200);
	REQUIRE(r.file.has_value());
	CHECK(body_of(r) == slip_bytes);
	CHECK(r.mime == std::string{media::mime_for_kind("pdf")});
	CHECK(header(r, "Content-Disposition") ==
	      "attachment; filename=\"Permiso de excursi_n.pdf\"; filename*=UTF-8''Permiso%20de%20excursi%C3%B3n.pdf");
	CHECK(header(r, "X-Content-Type-Options") == "nosniff");
	CHECK(header(r, "Cache-Control") == "no-store, private");
	CHECK(header(r, "Content-Security-Policy") == "default-src 'none'; style-src 'unsafe-inline'; sandbox");
}

TEST_CASE("a student for a parents' document gets the missing id's 404, byte for byte", "[document_resource]")
{
	env  e{"ntr-docres-student"};
	auto refused = e.answer(signed_in_as(auth::role::student), path_of(e.slip));
	auto missing = e.answer(signed_in_as(auth::role::student), path_of(e.slip + 1000));
	auto bad     = e.answer(signed_in_as(auth::role::student), "/x");
	check_same_refusal(refused, missing);
	check_same_refusal(refused, bad);

	// The set gains student: the same student, the next request, downloads it.
	REQUIRE(e.db
	          .update_document(
	            e.slip,
	            {.heading_id = e.heading, .title = "Field trip", .description = "", .roles = parents | students}, 1,
	            Wt::WDateTime::currentDateTime())
	          .has_value());
	auto allowed = e.answer(signed_in_as(auth::role::student), path_of(e.slip));
	CHECK(allowed.status == 200);
	CHECK(body_of(allowed) == slip_bytes);

	// And loses it again at the next request once the tick goes.
	REQUIRE(e.db
	          .update_document(e.slip,
	                           {.heading_id = e.heading, .title = "Field trip", .description = "", .roles = parents},
	                           1, Wt::WDateTime::currentDateTime())
	          .has_value());
	auto again = e.answer(signed_in_as(auth::role::student), path_of(e.slip));
	check_same_refusal(again, missing);
}

TEST_CASE("a coach downloads a document whose set lacks coach", "[document_resource]")
{
	env  e{"ntr-docres-coach"};
	auto r = e.answer(signed_in_as(auth::role::coach), path_of(e.slip));
	CHECK(r.status == 200);
	CHECK(body_of(r) == slip_bytes);
}

TEST_CASE("a row whose file was deleted is the ordinary 404", "[document_resource]")
{
	env e{"ntr-docres-no-file"};
	std::filesystem::remove(documents::stored_path(e.root, e.slip, "pdf"));
	auto gone    = e.answer(signed_in_as(auth::role::parent), path_of(e.slip));
	auto missing = e.answer(signed_in_as(auth::role::parent), path_of(e.slip + 1000));
	check_same_refusal(gone, missing);
}

TEST_CASE("an SVG downloads as an attachment, never inline", "[document_resource]")
{
	env        e{"ntr-docres-svg"};
	const auto svg = std::string{
	  "<svg xmlns=\"http://www.w3.org/2000/svg\"><script>alert(1)</script><rect width=\"1\" height=\"1\"/></svg>"};
	const auto id = e.add("Logo", "logo.svg", svg, parents);
	auto       r  = e.answer(signed_in_as(auth::role::parent), path_of(id));
	REQUIRE(r.status == 200);
	CHECK(r.mime == "image/svg+xml");
	CHECK(header(r, "Content-Disposition").starts_with("attachment; "));
	CHECK(body_of(r) == svg);
}

TEST_CASE("disposition_for keeps the real name encoded and an ASCII fallback", "[document_resource]")
{
	CHECK(document_resource::disposition_for("Permiso de excursión.pdf", "pdf") ==
	      "attachment; filename=\"Permiso de excursi_n.pdf\"; filename*=UTF-8''Permiso%20de%20excursi%C3%B3n.pdf");
	CHECK(document_resource::disposition_for("plan.pdf", "pdf") ==
	      "attachment; filename=\"plan.pdf\"; filename*=UTF-8''plan.pdf");
}

TEST_CASE("disposition_for: quotes, backslashes, CR and LF never reach the header raw", "[document_resource]")
{
	const auto d = document_resource::disposition_for("a\"b\\c\r\nSet-Cookie: x=1\r.pdf", "pdf");
	CHECK(d.find('\r') == std::string::npos);
	CHECK(d.find('\n') == std::string::npos);
	CHECK(d.find('\\') == std::string::npos);
	// Exactly the two quotes around the fallback.
	CHECK(std::ranges::count(d, '"') == 2);
	CHECK(d == "attachment; filename=\"a_b_cSet-Cookie: x=1.pdf\"; "
	           "filename*=UTF-8''a%22b%5Cc%0D%0ASet-Cookie%3A%20x%3D1%0D.pdf");
}

TEST_CASE("disposition_for: an empty fallback names the kind", "[document_resource]")
{
	CHECK(document_resource::disposition_for("", "pdf") ==
	      "attachment; filename=\"document.pdf\"; filename*=UTF-8''document.pdf");
	CHECK(document_resource::disposition_for("\r\n", "txt").starts_with("attachment; filename=\"document.txt\"; "));
}

TEST_CASE("disposition_for: a 200-character name stays one header line", "[document_resource]")
{
	const std::string name = std::string(196, 'a') + ".pdf";
	const auto        d    = document_resource::disposition_for(name, "pdf");
	CHECK(d.find('\r') == std::string::npos);
	CHECK(d.find('\n') == std::string::npos);
	CHECK(d == "attachment; filename=\"" + name + "\"; filename*=UTF-8''" + name);
}

TEST_CASE("the fallback name rule is shared, one function", "[document_resource]")
{
	CHECK(media::disposition_fallback_name("ok.pdf") == "ok.pdf");
	CHECK(media::disposition_fallback_name("a\"b\\c.pdf") == "a_b_c.pdf");
	CHECK(media::disposition_fallback_name("\x01\x7F\r\n") == "");
	CHECK(media::disposition_fallback_name("日本.pdf") == "__.pdf");
	CHECK(media::disposition_fallback_name(std::string(300, 'x')).size() == 200);
}

TEST_CASE("document links: /document/<id> for a link is the ordinary 404, byte for byte, even for a coach",
          "[document_resource][document_links]")
{
	env        e{"ntr-docres-link"};
	const auto link = e.db.insert_link({.heading_id  = e.heading,
	                                    .title       = "Game manual",
	                                    .description = "",
	                                    .roles       = parents,
	                                    .url         = "https://frc-manual.firstinspires.org/2027/manual.pdf"},
	                                   1);
	REQUIRE(link.has_value());
	const auto planted = documents::stored_path(e.root, *link, documents::link_kind);
	std::filesystem::create_directories(planted.parent_path());
	std::ofstream{planted} << "planted";

	for(const auto r: {auth::role::parent, auth::role::coach})
	{
		INFO(auth::to_string(r));
		auto refused = e.answer(signed_in_as(r), path_of(*link));
		auto missing = e.answer(signed_in_as(r), path_of(*link + 1000));
		check_same_refusal(refused, missing);
	}
}
