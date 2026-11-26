#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WAnchor.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WEvent.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>
#include <Wt/WText.h>
#include <Wt/WWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <memory>
#include <sstream>
#include <string>

#include "attendance/attendance_db.hpp"
#include "auth/user_db.hpp"
#include "qr/qr.hpp"
#include "widgets/user_admin_widget.hpp"

namespace
{
	// The host this file builds every widget for: main.cpp's own fallback
	// when NORTHTOWN_SITE_URL is unset, and the value tests/admin_test_fixture.hpp
	// puts in render_context::site_url. Named once so a claim-URL assertion
	// and the widget it asserts against cannot be given different hosts by
	// accident — which is the exact class of drift these tests exist to catch.
	const std::string test_site_url = "https://northtownrobotics.com";

	// Raw rendered markup. aria-label is an attribute string, not a widget
	// property with its own getter path from outside the widget, so this
	// reads the same thing a screen reader (or axe) would: what actually
	// serialises.
	std::string render(Wt::WWidget& widget)
	{
		std::stringstream out;
		widget.htmlText(out);
		return out.str();
	}

	// Builds the widget for actor_id and returns its rendered markup, on top
	// of render() above. Callers still construct their own WTestEnvironment
	// and WApplication first (widget construction needs an application
	// context to exist), the same as every other TEST_CASE in this file.
	std::string render_user_admin(auth::user_db& db, long long actor_id)
	{
		auth::session_data session;
		session.user_id = actor_id;
		const auto widget = make_user_admin_widget(db, session, test_site_url);
		return render(*widget);
	}

	// The widget carrying a given DOM id, or null. Same walk as
	// tests/admin_test_fixture.hpp's: Wt's own find() searches objectName,
	// not id, and this panel sets ids because ids are what a <label for>, an
	// aria-describedby and an e2e selector all address.
	//
	// Duplicated rather than shared because this target deliberately links a
	// far smaller source list than the admin fixture drags in (no content,
	// media, revision or mail wrappers at all) — see the comment on
	// test_user_admin_widget in tests/CMakeLists.txt.
	template<class T>
	T* find_by_id(Wt::WWidget& root, const std::string& id)
	{
		if(root.id() == id)
		{
			return dynamic_cast<T*>(&root);
		}
		for(auto* const child: root.children())
		{
			if(child == nullptr)
			{
				continue;
			}
			if(auto* const found = find_by_id<T>(*child, id); found != nullptr)
			{
				return found;
			}
		}
		return nullptr;
	}

	// Empty when no such element exists, so a caller can assert on the absence
	// of an element as readily as on its text.
	std::string text_of(Wt::WWidget& root, const std::string& id)
	{
		auto* const text = find_by_id<Wt::WText>(root, id);
		return text == nullptr ? std::string{} : text->text().toUTF8();
	}

	// Presses the control a coach would press. Every handler on this panel
	// ends in build(), so any pointer found before the click is dangling
	// afterwards — look things up again, never cache them across a press.
	void click(Wt::WWidget& root, const std::string& id)
	{
		auto* const button = find_by_id<Wt::WPushButton>(root, id);
		REQUIRE(button != nullptr);
		button->clicked().emit(Wt::WMouseEvent{});
	}

	// A live panel, a real coach behind it, and one member to mint links for.
	// The claim-link tests need the widget OBJECT rather than render()'s
	// output, because minting means pressing the button a coach presses —
	// asserting against a hand-assembled string would pass just as happily if
	// nothing were wired to it.
	struct claim_link_fixture
	{
		Wt::Test::WTestEnvironment   env;
		Wt::WApplication             app{env};
		auth::user_db                db{":memory:"};
		auth::session_data           session;
		long long                    member_id{0};
		std::unique_ptr<Wt::WWidget> widget;

		claim_link_fixture()
		{
			// list_users() re-derives the actor's authority from their own row
			// in the database and never from session_data, so the acting
			// session needs a real manage_users-holding account behind it, not
			// just a hand-set capability bit. actor_id 0 is "the system", the
			// path --create-admin uses.
			const auto coach = db.create_user("coach", "Coach", auth::role::coach, 0);
			REQUIRE(coach.has_value());
			const auto member = db.create_user("ada", "Ada", auth::role::student, 0);
			REQUIRE(member.has_value());

			member_id       = member->user_id;
			session.user_id = coach->user_id;
			widget          = make_user_admin_widget(db, session, test_site_url);
			REQUIRE(widget != nullptr);
		}

		// "New claim link" on the member's row — a coach's actual route to a
		// link, and the one that reaches the same m_last_claim_path the create
		// form sets.
		void mint_a_claim_link() { click(*widget, "new-claim-link-" + std::to_string(member_id)); }

		// Empty when no link is on screen, so absence is as assertable as text.
		std::string claim_link_text() const { return text_of(*widget, "claim-link"); }

		// The URL as a coach reads it off the screen — lifted out of the
		// visible sentence rather than rebuilt from the token, so a test
		// comparing this against the QR is comparing the two things that have
		// to agree, not two restatements of the same private variable.
		std::string claim_url_from_link_text() const
		{
			const auto text = claim_link_text();
			const auto at   = text.find("https://");
			return at == std::string::npos ? std::string{} : text.substr(at);
		}

		// The SVG exactly as it reaches the page.
		std::string qr_svg_markup() const { return text_of(*widget, "claim-qr-image"); }
	};

} // namespace

TEST_CASE("every role picker names the person it changes")
{
	// Commit 7bc5425 fixed two axe-found violations in the same pass (see
	// docs/known-issues.md): a roster of fifteen accounts renders fifteen
	// <select> elements all announced identically as "Role" to a screen
	// reader, which cannot tell them apart; and this widget's own "Accounts"
	// heading was an <h3> with nothing above it at an <h2> (members_gate's
	// own heading is always empty in production — see the comment on
	// members_section.cpp's sibling "Sign-in methods" heading, which the same
	// commit fixed for the same reason). Until now the only thing pinning
	// either fix was a full Playwright run.
	//
	// The aria-label is asserted per-row on two distinctly-named accounts
	// rather than with a single find() on the whole document: a single-user
	// test would pass against a shared, non-per-row label just as easily as
	// against the real fix, and this branch has already caught tests
	// satisfied by the wrong part of a rendered page. This render already
	// includes the "Accounts" heading — the acting session holds
	// manage_users, which is what makes the role/aria-label assertions below
	// possible in the first place — so the heading check rides along rather
	// than needing a fixture of its own.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};

	// list_users() re-derives the actor's authority from their own row in
	// the database (never from session_data), so the acting session needs a
	// real manage_users-holding account behind it, not just a hand-set
	// capability bit.
	const auto actor = db.create_user("coach", "Coach", auth::role::coach, 0);
	REQUIRE(actor.has_value());

	// actor_id 0 is "the system", the same path --create-admin uses, and the
	// only one available before any account exists to act as.
	REQUIRE(db.create_user("first.member", "First Member", auth::role::student, 0).has_value());
	REQUIRE(db.create_user("second.member", "Second Member", auth::role::mentor, 0).has_value());

	auth::session_data session;
	session.user_id = actor->user_id;

	const auto widget = make_user_admin_widget(db, session, test_site_url);
	REQUIRE(widget != nullptr);
	const auto html = render(*widget);

	CHECK(html.find("aria-label=\"Role for first.member\"") != std::string::npos);
	CHECK(html.find("aria-label=\"Role for second.member\"") != std::string::npos);

	// The other half of 7bc5425: "Accounts" is an <h2>, and — same reasoning
	// as members_section.cpp's equivalent check — presence alone would be
	// satisfied by a regression that added an h2 elsewhere while this
	// widget's own heading stayed broken, so absence of any <h3> is asserted
	// too.
	CHECK(html.find("<h2") != std::string::npos);
	CHECK(html.find("<h3") == std::string::npos);
}

TEST_CASE("the members list shows whether an account can receive mail")
{
	// So a coach can answer "why did X not get the reset link" without opening
	// the database. Read-only: an address is the member's own to set, and a
	// coach who could set one could point it at themselves.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("boss", "The Boss", auth::role::admin, 0);
	REQUIRE(admin.has_value());

	const auto none_yet = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(none_yet.has_value());

	const auto unconfirmed = db.create_user("grace", "Grace", auth::role::student, 0);
	REQUIRE(unconfirmed.has_value());
	REQUIRE(db.set_email(unconfirmed->user_id, "grace@example.org", unconfirmed->user_id) ==
	        auth::email_error::none);

	const auto confirmed = db.create_user("kath", "Katherine", auth::role::student, 0);
	REQUIRE(confirmed.has_value());
	REQUIRE(db.set_email(confirmed->user_id, "kath@example.org", confirmed->user_id) ==
	        auth::email_error::none);
	const auto token = db.mint_verification_token(confirmed->user_id, confirmed->user_id, "kath@example.org");
	REQUIRE(token.has_value());
	REQUIRE(db.redeem_verification(*token));

	const auto html = render_user_admin(db, admin->user_id);

	CHECK(html.find("No email address") != std::string::npos);
	CHECK(html.find("No address<") == std::string::npos);
	CHECK(html.find("Not confirmed") != std::string::npos);
	CHECK(html.find("Confirmed") != std::string::npos);
}

TEST_CASE("the members list never prints a member's actual address")
{
	// It is tier-2 person-identifying data. A coach needs to know whether mail
	// can reach someone, not what their address is — and this screen is on a
	// laptop in a shop with other people in the room.
	Wt::Test::WTestEnvironment env;
	Wt::WApplication           app{env};

	auth::user_db db{":memory:"};
	const auto    admin = db.create_user("boss", "The Boss", auth::role::admin, 0);
	REQUIRE(admin.has_value());
	const auto member = db.create_user("ada", "Ada", auth::role::student, 0);
	REQUIRE(member.has_value());
	REQUIRE(db.set_email(member->user_id, "ada@example.org", member->user_id) == auth::email_error::none);

	CHECK(render_user_admin(db, admin->user_id).find("ada@example.org") == std::string::npos);
}

TEST_CASE("the claim link is shown as an absolute URL")
{
	// It used to be a bare path — "/claim/<token>" — which quietly expected
	// the coach to know the host and prepend it themselves. The QR needs an
	// absolute URL to be worth scanning at all, and once the URL exists the
	// text should say the same thing the QR encodes rather than a shortened
	// version of it.
	claim_link_fixture f;
	f.mint_a_claim_link();

	const auto text = f.claim_link_text();
	CHECK(text.find("https://northtownrobotics.com/claim/") != std::string::npos);
	// The token is still there in full: making the text absolute must not
	// have turned it into a host with a truncated or elided path.
	CHECK(f.claim_url_from_link_text().size() == test_site_url.size() + std::string{"/claim/"}.size() + 64);
}

TEST_CASE("a QR code is rendered beside the claim link")
{
	claim_link_fixture f;
	f.mint_a_claim_link();

	REQUIRE(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);
	// And it really is an inline <svg> on the page, not an escaped string of
	// angle brackets: Wt sanitises XHTML text by default, so a WText left on
	// the default format would render the markup as visible text and the
	// id-presence check above would pass over a QR nobody can scan.
	const auto html = render(*f.widget);
	CHECK(html.find("<svg") != std::string::npos);
	CHECK(html.find("&lt;svg") == std::string::npos);

	// No new exposure surface: the token reaches the page as inline SVG and
	// in no other form. A data: URI would be cached by the browser, and an
	// image route would put a full account-takeover secret into a URL the
	// reverse proxy logs.
	CHECK(html.find("data:") == std::string::npos);
	CHECK(html.find("download") == std::string::npos);
}

TEST_CASE("the QR encodes exactly the URL the link text shows")
{
	// The property that actually matters. A coach reads one thing aloud and
	// a phone opens another only if these two disagree, and they can only
	// disagree if the widget builds the URL twice.
	claim_link_fixture f;
	f.mint_a_claim_link();

	const auto shown = f.claim_url_from_link_text();
	REQUIRE(shown.find("https://northtownrobotics.com/claim/") == 0);

	const auto expected_svg = qr::svg_for(shown, "QR code for this claim link");
	REQUIRE(expected_svg.has_value());

	// Compared AFTER the same XHTML filtering the widget's own WText applies,
	// not against svg_for's raw string. The widget stores its markup in a
	// WText set to TextFormat::XHTML, and that filter rewrites `<rect/>` into
	// `<rect></rect>` — a change that renders identically and says nothing
	// about which URL was encoded.
	//
	// Byte-equality against the raw string used to hold only because this
	// panel used UnsafeXHTML, which stores the string verbatim. That made
	// this assertion quietly load-bearing for the storage FORMAT as well as
	// for the property in the comment above, so dropping the unsafe format
	// broke it while the property itself was still perfectly true. Filtering
	// both sides identically leaves exactly the original question — did the
	// widget encode the URL it displayed — and answers it independently of
	// how any future Wt normalises markup.
	Wt::WText filtered_expectation;
	filtered_expectation.setTextFormat(Wt::TextFormat::XHTML);
	filtered_expectation.setText(Wt::WString::fromUTF8(*expected_svg));

	CHECK(f.qr_svg_markup() == filtered_expectation.text().toUTF8());
}

TEST_CASE("no QR is shown when there is no claim link")
{
	// The panel renders on every visit to /members — this widget is appended
	// to the signed-in account panel by members_section, and never appears on
	// any /admin route at all. That distinction is not pedantry: believing it
	// lived under /admin is exactly what left this feature outside the axe
	// sweep, because admin.spec.ts's route scans cannot reach it. The QR
	// appears only after a mint.
	claim_link_fixture f;

	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);

	// And "shown once" is a promise about the next visit, not just this one:
	// a second panel over the same database, built after a real mint, starts
	// with neither. The raw token only ever existed in the response that
	// minted it — the database holds its hash — so there is nothing for a
	// later panel to show even if it wanted to.
	f.mint_a_claim_link();
	REQUIRE(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);

	const auto next_visit = make_user_admin_widget(f.db, f.session, test_site_url);
	CHECK(find_by_id<Wt::WWidget>(*next_visit, "claim-link") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*next_visit, "claim-qr") == nullptr);
}

TEST_CASE("the QR disappears exactly when the link text does")
{
	// Same lifetime as the link text it sits beside — the "shown once"
	// promise has to cover both or it is not true.
	//
	// Note carefully what "the panel rebuilds" can mean here, because the
	// obvious assertion is the wrong one. build() does NOT clear
	// m_last_claim_path, so a rebuild driven by some unrelated control on
	// this panel re-renders the link text; asserting that the QR vanished at
	// that moment would be asserting a DIVERGENCE between the two, which is
	// the single thing this property exists to prevent. The rebuilds that
	// genuinely end the display are a fresh panel (covered above) and a
	// re-mint that failed, which is the path driven here: the widget clears
	// the stale path itself so a dead link cannot sit under a failure
	// message. Both elements must go, together, on the same build().
	claim_link_fixture f;
	f.mint_a_claim_link();
	REQUIRE(find_by_id<Wt::WWidget>(*f.widget, "claim-link") != nullptr);
	REQUIRE(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);

	// An unrelated rebuild first: the two stay together rather than one of
	// them surviving it alone.
	click(*f.widget, "apply-role-" + std::to_string(f.member_id));
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") != nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") != nullptr);

	// Now the account goes away underneath the panel, so the next press of
	// the button still on screen mints nothing.
	REQUIRE(f.db.remove_user(f.member_id, f.session.user_id) == auth::admin_error::none);
	f.mint_a_claim_link();

	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-link") == nullptr);
	CHECK(find_by_id<Wt::WWidget>(*f.widget, "claim-qr") == nullptr);
}

TEST_CASE("the link text comes before the QR in the DOM")
{
	// The accessible path is first. A QR that precedes it makes a screen
	// reader announce an image before the thing it duplicates — and the link
	// text is the affordance that works with no camera in the room at all.
	//
	// Asserted against what actually serialises rather than against child
	// indices, because document order is what a reader and axe both walk.
	claim_link_fixture f;
	f.mint_a_claim_link();

	const auto html    = render(*f.widget);
	const auto link_at = html.find("id=\"claim-link\"");
	const auto qr_at   = html.find("id=\"claim-qr\"");
	REQUIRE(link_at != std::string::npos);
	REQUIRE(qr_at != std::string::npos);
	CHECK(link_at < qr_at);
}

namespace
{
	// An admin, a coach, and one account of each role that may not hold the
	// grant, with the panel built for whichever of the first two is viewing.
	struct attendance_grant_fixture
	{
		Wt::Test::WTestEnvironment   env;
		Wt::WApplication             app{env};
		auth::user_db                db{":memory:"};
		auth::session_data           session;
		long long                    admin_id{0};
		long long                    coach_id{0};
		long long                    mentor_id{0};
		long long                    student_id{0};
		long long                    parent_id{0};
		std::unique_ptr<Wt::WWidget> widget;

		attendance_grant_fixture()
		{
			admin_id   = db.create_user("root", "Root", auth::role::admin, 0)->user_id;
			coach_id   = db.create_user("cass", "Cass", auth::role::coach, 0)->user_id;
			mentor_id  = db.create_user("mona", "Mona", auth::role::mentor, 0)->user_id;
			student_id = db.create_user("sam", "Sam", auth::role::student, 0)->user_id;
			parent_id  = db.create_user("pat", "Pat", auth::role::parent, 0)->user_id;
		}

		void view_as(long long id)
		{
			session = auth::session_data{};
			REQUIRE(db.load_session(id, session));
			widget = make_user_admin_widget(db, session, test_site_url);
		}

		Wt::WPushButton* control_for(long long id) const
		{
			return find_by_id<Wt::WPushButton>(*widget, "attendance-editor-" + std::to_string(id));
		}
	};
} // namespace

TEST_CASE("an admin sees the attendance-editor control on coach and admin rows only")
{
	attendance_grant_fixture f;
	f.view_as(f.admin_id);

	REQUIRE(f.control_for(f.coach_id) != nullptr);
	REQUIRE(f.control_for(f.admin_id) != nullptr);
	CHECK(f.control_for(f.mentor_id) == nullptr);
	CHECK(f.control_for(f.student_id) == nullptr);
	CHECK(f.control_for(f.parent_id) == nullptr);

	// Named per row, like every other control in this list.
	const auto html = render(*f.widget);
	CHECK(html.find("aria-label=\"Allow attendance editing for cass\"") != std::string::npos);
	CHECK(html.find("aria-label=\"Allow attendance editing for root\"") != std::string::npos);
	CHECK(text_of(*f.widget, "attendance-editor-state-" + std::to_string(f.coach_id)) ==
	      "Does not edit attendance");

	// Without JavaScript the press is a post of the page's one form, which
	// also holds the create form's required Username: without formnovalidate
	// the browser refuses it and nothing happens.
	CHECK(f.control_for(f.coach_id)->attributeValue("formnovalidate") == "formnovalidate");
}

TEST_CASE("a coach sees no attendance-editor control at all")
{
	attendance_grant_fixture f;
	REQUIRE(f.db.set_attendance_editor(f.admin_id, f.coach_id, true));
	f.view_as(f.coach_id);

	for(const auto id: {f.admin_id, f.coach_id, f.mentor_id, f.student_id, f.parent_id})
	{
		INFO("row " << id);
		CHECK(f.control_for(id) == nullptr);
	}
	CHECK(render(*f.widget).find("attendance editing") == std::string::npos);
}

TEST_CASE("an admin grants and removes the attendance-editor permission from the list")
{
	attendance_grant_fixture f;
	f.view_as(f.admin_id);

	click(*f.widget, "attendance-editor-" + std::to_string(f.coach_id));
	CHECK(f.db.is_attendance_editor(f.coach_id));
	CHECK(text_of(*f.widget, "attendance-editor-state-" + std::to_string(f.coach_id)) == "Edits attendance");
	REQUIRE(f.control_for(f.coach_id) != nullptr);
	CHECK(f.control_for(f.coach_id)->text().toUTF8() == "Remove attendance editing");
	CHECK(text_of(*f.widget, "user-admin-summary").find("cass") != std::string::npos);

	click(*f.widget, "attendance-editor-" + std::to_string(f.coach_id));
	CHECK_FALSE(f.db.is_attendance_editor(f.coach_id));
	CHECK(f.control_for(f.coach_id)->text().toUTF8() == "Allow attendance editing");

	// An admin granting it to themselves: the panel's own session picks it up
	// at once rather than at the next navigation.
	click(*f.widget, "attendance-editor-" + std::to_string(f.admin_id));
	CHECK(f.db.is_attendance_editor(f.admin_id));
	CHECK(auth::can(f.session.capabilities, auth::capability::edit_attendance));
}

TEST_CASE("a demoted admin's stale panel cannot grant the permission")
{
	attendance_grant_fixture f;
	f.view_as(f.admin_id);

	// Another admin demotes this one to coach while the panel is open.
	const auto other = f.db.create_user("other", "Other", auth::role::admin, 0)->user_id;
	REQUIRE(f.db.change_role(f.admin_id, auth::role::coach, other) == auth::admin_error::none);

	click(*f.widget, "attendance-editor-" + std::to_string(f.coach_id));
	CHECK_FALSE(f.db.is_attendance_editor(f.coach_id));
}

TEST_CASE("every row button skips the create form's validation, so it works without JavaScript")
{
	// Without JavaScript this whole panel is one form, and it holds the create
	// form's required Username. A row button without formnovalidate is a post
	// the browser refuses over that empty field: the press does nothing.
	attendance_grant_fixture f;
	f.view_as(f.admin_id);

	for(const auto& id: {"apply-role-" + std::to_string(f.coach_id), "new-claim-link-" + std::to_string(f.coach_id),
	                     "delete-user-" + std::to_string(f.coach_id),
	                     "attendance-editor-" + std::to_string(f.coach_id)})
	{
		INFO("button " << id);
		auto* const button = find_by_id<Wt::WPushButton>(*f.widget, id);
		REQUIRE(button != nullptr);
		CHECK(button->attributeValue("formnovalidate") == "formnovalidate");
	}
}

namespace
{
	// The number field (attendance spec §1-2): a coach holding edit_attendance,
	// one without, and two students. Both stores in memory — the field needs
	// no hook, only the store and the person lookup that reads this user_db.
	struct number_field_fixture
	{
		Wt::Test::WTestEnvironment   env;
		Wt::WApplication             app{env};
		auth::user_db                db{":memory:"};
		attendance::attendance_db    store{":memory:", attendance::people_from(db)};
		auth::session_data           session;
		long long                    admin_id{0};
		long long                    editor_id{0};
		long long                    coach_id{0};
		long long                    student_id{0};
		long long                    other_student_id{0};
		long long                    mentor_id{0};
		std::unique_ptr<Wt::WWidget> widget;

		number_field_fixture()
		{
			admin_id         = db.create_user("root", "Root", auth::role::admin, 0)->user_id;
			editor_id        = db.create_user("eddie", "Eddie", auth::role::coach, 0)->user_id;
			coach_id         = db.create_user("cass", "Cass", auth::role::coach, 0)->user_id;
			student_id       = db.create_user("sam", "Sam", auth::role::student, 0)->user_id;
			other_student_id = db.create_user("ria", "Ria", auth::role::student, 0)->user_id;
			mentor_id        = db.create_user("mona", "Mona", auth::role::mentor, 0)->user_id;
			REQUIRE(db.set_attendance_editor(admin_id, editor_id, true));
			store.set_editors(attendance::editors_from(db));
		}

		void view_as(long long id, attendance::attendance_db* attendance)
		{
			session = auth::session_data{};
			REQUIRE(db.load_session(id, session));
			widget = make_user_admin_widget(db, session, test_site_url, attendance);
		}

		Wt::WLineEdit* field_for(long long id) const
		{
			return find_by_id<Wt::WLineEdit>(*widget, "attendance-number-" + std::to_string(id));
		}

		void save(long long id, const std::string& number)
		{
			auto* const field = field_for(id);
			REQUIRE(field != nullptr);
			field->setText(Wt::WString::fromUTF8(number));
			click(*widget, "attendance-number-save-" + std::to_string(id));
		}

		std::string summary() const { return text_of(*widget, "user-admin-summary"); }
	};
} // namespace

TEST_CASE("an attendance editor sees a number field on student rows only")
{
	number_field_fixture f;
	f.view_as(f.editor_id, &f.store);

	REQUIRE(f.field_for(f.student_id) != nullptr);
	REQUIRE(f.field_for(f.other_student_id) != nullptr);
	for(const auto id: {f.admin_id, f.editor_id, f.coach_id, f.mentor_id})
	{
		INFO("row " << id);
		CHECK(f.field_for(id) == nullptr);
	}

	const auto html = render(*f.widget);
	CHECK(html.find("aria-label=\"Attendance number for sam\"") != std::string::npos);
	CHECK(html.find("aria-label=\"Save attendance number for sam\"") != std::string::npos);
	// A visible label, tied to the field.
	CHECK(html.find("for=\"attendance-number-" + std::to_string(f.student_id) + "\"") != std::string::npos);

	auto* const save =
	  find_by_id<Wt::WPushButton>(*f.widget, "attendance-number-save-" + std::to_string(f.student_id));
	REQUIRE(save != nullptr);
	CHECK(save->attributeValue("formnovalidate") == "formnovalidate");
}

TEST_CASE("a viewer without edit_attendance sees no number field")
{
	number_field_fixture f;
	REQUIRE_FALSE(f.store.assign_number(f.student_id, "1234").has_value());

	SECTION("a coach without the grant")
	{
		f.view_as(f.coach_id, &f.store);
	}
	SECTION("an admin without the grant")
	{
		f.view_as(f.admin_id, &f.store);
	}
	CHECK(f.field_for(f.student_id) == nullptr);
	const auto html = render(*f.widget);
	CHECK(html.find("attendance-number") == std::string::npos);
	// Nor the number itself.
	CHECK(html.find("1234") == std::string::npos);
}

TEST_CASE("no attendance store, no number field")
{
	number_field_fixture f;
	f.view_as(f.editor_id, nullptr);
	CHECK(f.field_for(f.student_id) == nullptr);
}

TEST_CASE("an attendance editor assigns, changes and removes a number from the list")
{
	number_field_fixture f;
	f.view_as(f.editor_id, &f.store);

	f.save(f.student_id, "1234");
	CHECK(f.store.number_of(f.student_id) == "1234");
	CHECK(f.summary() == "'sam' now has attendance number 1234.");
	// The rebuilt field shows it.
	REQUIRE(f.field_for(f.student_id) != nullptr);
	CHECK(f.field_for(f.student_id)->text().toUTF8() == "1234");

	f.save(f.student_id, " 5678 ");
	CHECK(f.store.number_of(f.student_id) == "5678");

	f.save(f.student_id, "");
	CHECK_FALSE(f.store.number_of(f.student_id).has_value());
	CHECK(f.summary() == "Removed the attendance number from 'sam'.");
	CHECK(f.field_for(f.student_id)->text().toUTF8().empty());
}

TEST_CASE("a refused number is reported, and nothing is assigned")
{
	number_field_fixture f;
	f.view_as(f.editor_id, &f.store);

	f.save(f.student_id, "1234");
	f.save(f.other_student_id, "1234");
	CHECK(f.summary() == "That number already belongs to Sam.");
	CHECK_FALSE(f.store.number_of(f.other_student_id).has_value());

	f.save(f.other_student_id, "12-34");
	CHECK(f.summary() == "An attendance number is 1 to 8 digits, with nothing else in it.");
	CHECK_FALSE(f.store.number_of(f.other_student_id).has_value());
}

TEST_CASE("a panel left open after the grant is removed cannot change a number")
{
	number_field_fixture f;
	f.view_as(f.editor_id, &f.store);
	REQUIRE(f.db.set_attendance_editor(f.admin_id, f.editor_id, false));

	f.save(f.student_id, "1234");
	CHECK_FALSE(f.store.number_of(f.student_id).has_value());
	CHECK(f.summary() == "You cannot change attendance numbers.");
}

TEST_CASE("a grant removed between the widget's check and the write writes nothing")
{
	number_field_fixture f;
	REQUIRE_FALSE(f.store.assign_number(f.student_id, "1234").has_value());
	f.view_as(f.editor_id, &f.store);

	// The widget's own read still says yes; the store's read, under the
	// write lock, is the one that sees the removal. Standing in for an
	// admin's removal committing after the click's first check.
	bool removed = false;
	f.store.set_editors([&](long long actor) {
		removed = true;
		return actor != f.editor_id && f.db.is_attendance_editor(actor);
	});

	f.save(f.other_student_id, "5678");
	CHECK(removed);
	CHECK_FALSE(f.store.number_of(f.other_student_id).has_value());
	CHECK(f.summary() == "You cannot change attendance numbers.");

	f.save(f.student_id, "");
	CHECK(f.store.number_of(f.student_id) == "1234");
	CHECK(f.summary() == "You cannot change attendance numbers.");
}

TEST_CASE("a coach sees a link to each student's attendance record, and none on other rows")
{
	number_field_fixture f;
	f.view_as(f.coach_id, &f.store);

	auto* const link = find_by_id<Wt::WAnchor>(*f.widget, "attendance-record-" + std::to_string(f.student_id));
	REQUIRE(link != nullptr);
	CHECK(link->link().internalPath() == "/attendance/student/" + std::to_string(f.student_id));
	CHECK(link->attributeValue("aria-label") == "Attendance record for sam");
	for(const auto id: {f.admin_id, f.editor_id, f.coach_id, f.mentor_id})
	{
		INFO("row " << id);
		CHECK(find_by_id<Wt::WAnchor>(*f.widget, "attendance-record-" + std::to_string(id)) == nullptr);
	}
}
