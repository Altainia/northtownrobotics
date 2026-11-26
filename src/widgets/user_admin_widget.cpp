#include "user_admin_widget.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLabel.h>
#include <Wt/WLink.h>
#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <format>
#include <string>

#include "attendance/attendance_db.hpp"
#include "attendance/attendance_routes.hpp"
#include "form_field.hpp"
#include "paths.hpp"
#include "qr/qr.hpp"
#include "text.hpp"

#include "widgets/ui_text.hpp"

user_admin_widget::user_admin_widget(auth::user_db& users, auth::session_data& session,
                                     const std::string& site_url, attendance::attendance_db* attendance):
  m_users{users}, m_session{session}, m_attendance{attendance}, m_site_url{site_url}
{
	setStyleClass("user-admin");

	auto* const heading = addNew<Wt::WText>("Accounts");
	heading->setInline(false);
	// h2, a sibling of members_section's "Sign-in methods" heading, not a
	// child of it: this widget is appended directly to the account panel, not
	// nested under the sign-in methods list. See the comment on that heading
	// for why h3 would skip a level.
	heading->setHtmlTagName("h2");

	// No live region: this panel has only failures to report, and
	// announce() is never called on it.
	m_status.attach(this, "user-admin-summary", /*with_live_region=*/false);
	m_body    = addNew<Wt::WContainerWidget>();
	build();
}

void user_admin_widget::report(const std::string& message)
{
	// status_region sets format before text, which matters here: these
	// messages can carry a person-typed username (e.g. "Deleted the account
	// 'alice'.") and setText() sanitises against whatever format is current
	// at that instant.
	m_status.report(message);
}

void user_admin_widget::build()
{
	m_body->clear();
	build_create_form(m_body);
	build_user_list(m_body);
}

void user_admin_widget::build_create_form(Wt::WContainerWidget* parent)
{
	auto* const form = parent->addNew<Wt::WContainerWidget>();
	form->setStyleClass("members-form create-user-form");

	const auto username =
	  add_form_field(form, "new-user-username", "Username", std::make_unique<Wt::WLineEdit>(), true);
	const auto display_name =
	  add_form_field(form, "new-user-display-name", "Display name", std::make_unique<Wt::WLineEdit>(), false);

	auto picker = std::make_unique<Wt::WComboBox>();
	// Driven off all_roles, so a sixth role cannot become un-assignable
	// through the only UI that assigns roles.
	for(const auto r: auth::all_roles)
	{
		picker->addItem(std::string{auth::role_label(r)});
	}
	const auto role_field = add_form_field(form, "new-user-role", "Role", std::move(picker), true);

	auto* const submit = form->addNew<Wt::WPushButton>("Create account");
	submit->setStyleClass("button button-primary create-user-submit");

	submit->clicked().connect([this, username, display_name, role_field] {
		clear_field_error(username);

		const auto typed = username.control->valueText().toUTF8();
		const auto index = dynamic_cast<Wt::WComboBox*>(role_field.control)->currentIndex();
		const auto chosen =
		  auth::all_roles.at(static_cast<std::size_t>(index < 0 ? 0 : index));

		const auto created =
		  m_users.create_user(typed, display_name.control->valueText().toUTF8(), chosen, m_session.user_id);

		if(!created.has_value())
		{
			switch(created.error())
			{
			case auth::create_error::username_taken:
				set_field_error(username, "That username is already taken.");
				report("That username is already taken. Please choose another.");
				break;
			case auth::create_error::invalid_username:
				set_field_error(username, "Use lowercase letters, digits, and . - _ only.");
				report("A username may contain lowercase letters, digits, and the characters "
				       ". - _ only, and must be at most 64 characters.");
				break;
			case auth::create_error::not_permitted:
				// Two distinct causes, one message, exactly as for
				// change_role: the actor no longer holds manage_users (this
				// session's capability set is derived once at construction and
				// can be stale), or the chosen role carries a capability they
				// do not hold. user_db does not tell the two apart in its
				// return value, so neither does this.
				report("You cannot create that account.");
				break;
			case auth::create_error::none:
				break;
			}
			return;
		}

		// The raw token exists only in this response: the database holds its
		// hash. Showing it is not a convenience — it is the only chance
		// anyone has to read it.
		m_last_claim_path = std::string{paths::claim_prefix} + created->claim_token;
		// Success also goes through report(): the delete handler already
		// proves this is safe (it calls report() on every outcome, so a
		// stale message never survives a later action). Creation's success
		// path skipped it, which left a validation error from an earlier,
		// failed attempt on screen — accurate but stale text — right next
		// to a brand-new claim link. report() unconditionally replaces the
		// summary's text, so the old message cannot linger.
		report("Account created for '" + typed + "'. Copy the claim link below — it is shown once.");
		build();
	});

	if(!m_last_claim_path.empty())
	{
		// Built ONCE, here, and used for both the text a coach reads aloud and
		// the QR a phone scans. Two separate constructions of "the site plus
		// the path" can drift — a trailing slash on one side, a stale copy on
		// the other — and the failure mode is a coach reading out one URL
		// while the student's phone opens a different one. Same concatenation
		// members_section already uses for the verification link.
		//
		// Absolute, where this used to print the bare path: the path expected
		// the coach to know the host and type it themselves, and a QR
		// containing a path opens nothing at all.
		const auto claim_url = m_site_url + m_last_claim_path;

		auto* const link = form->addNew<Wt::WText>();
		link->setId("claim-link");
		link->setInline(false);
		link->setStyleClass("claim-link");
		// Wording is deliberately neutral about which act produced the link:
		// creation and re-issue both land here, and report() above already
		// says which one happened and for whom.
		ui::set_plain_text(
		  link, "Give this link to the member — it works once and expires in 7 days: " + claim_url);
		// Announced, because it appears without a page change and is the one
		// piece of text on this panel that cannot be recovered if missed.
		link->setAttributeValue("role", "status");
		link->setAttributeValue("aria-live", "polite");

		// The QR goes AFTER the link text, never before it. The text is the
		// accessible path — the thing that works with no camera, and the thing
		// a screen reader can actually convey — and an image announced ahead of
		// the content it duplicates makes that reader hear the copy before the
		// original.
		//
		// Rendered here and nowhere else, inside the same `m_last_claim_path`
		// guard as the link text, so the two have one lifetime and not two:
		// wherever the raw token is already on screen the QR is too, and
		// wherever it is not, there is no QR either. It adds no exposure
		// surface of its own — no route, no image resource, no data: URI, no
		// file, no download — because the token it carries is a full
		// account-takeover secret and a route would put it somewhere the
		// reverse proxy logs.
		if(const auto svg = qr::svg_for(claim_url, "QR code for this claim link"); svg.has_value())
		{
			auto* const code = form->addNew<Wt::WContainerWidget>();
			code->setId("claim-qr");
			code->setStyleClass("claim-qr");

			auto* const image = code->addNew<Wt::WText>();
			image->setId("claim-qr-image");
			image->setInline(false);
			// Plain XHTML, not UnsafeXHTML. This line used to say the
			// unsafe format was required because "Wt sanitises XHTML text by
			// default and would strip the <svg> entirely, leaving a blank
			// box". That is not true, and it was never true of this markup.
			//
			// Measured rather than reasoned about, because the claim had
			// stood unchallenged long enough to be quoted elsewhere: a probe
			// built against this project's own Wt, feeding qr::svg_for's
			// real output through a WText set to XHTML, gets back the <svg>
			// intact — element and all its children, `viewBox` with its
			// capital B unharmed (SVG attribute names are case-sensitive and
			// this was the one thing worth doubting), `xmlns`, `role` and
			// `aria-label`. The filter's only edit is expanding `<rect/>`
			// into `<rect></rect>`, which renders identically.
			//
			// So the unsafe format bought nothing here and cost the panel
			// that renders a full account-takeover token its one guarantee
			// that no markup reaches the DOM unfiltered. The safety argument
			// the old comment made — svg_for builds every byte from our own
			// code, and its only variable input is attribute-escaped inside
			// svg_for — was sound, and is why this was never a live
			// vulnerability. It is simply not needed to hold.
			//
			// The e2e decoder round-trip in e2e/specs/members.spec.ts is
			// what would catch a future Wt whose filter does start mangling
			// this: it screenshots the rendered code and decodes it with
			// jsQR, so a stripped or altered SVG fails as an unreadable QR
			// rather than as a silently blank box.
			image->setTextFormat(Wt::TextFormat::XHTML);
			image->setText(Wt::WString::fromUTF8(*svg));

			// Visible, not just an aria-label: a sighted coach who has never
			// seen this panel before needs to be told what the square is for,
			// and "scan" is the instruction the QR itself cannot carry.
			auto* const caption = code->addNew<Wt::WText>(
			  "Scan this code to open the same link on the member's phone.");
			caption->setInline(false);
			caption->setStyleClass("claim-qr-caption");
		}
		// No else. A refused encode (qr::encode_error::too_long — a host name
		// long enough to push the claim URL past version 10) renders no QR and
		// says nothing about it: the link above is untouched and still works,
		// and an error message about a QR the coach may never have wanted is
		// noise on the one screen where they most need to read carefully.
	}
}

void user_admin_widget::build_user_list(Wt::WContainerWidget* parent)
{
	auto* const list = parent->addNew<Wt::WContainerWidget>();
	list->setStyleClass("user-list");
	list->setHtmlTagName("ul");

	for(const auto& user: m_users.list_users(m_session.user_id))
	{
		auto* const row = list->addNew<Wt::WContainerWidget>();
		row->setHtmlTagName("li");
		row->setStyleClass("user-row");

		auto* const name = row->addNew<Wt::WText>();
		name->setStyleClass("user-row-name");
		// Plain: a display name is text a person typed.
		ui::set_plain_text(name, user.username + " — " + user.display_name);

		auto* const role_text = row->addNew<Wt::WText>();
		role_text->setStyleClass("user-row-role");
		role_text->setText(Wt::WString::fromUTF8(std::string{auth::role_label(user.user_role)}));

		if(!user.has_password)
		{
			auto* const pending = row->addNew<Wt::WText>("claim link not yet used");
			pending->setStyleClass("user-row-pending");
		}

		// Read-only, and never the address itself: this screen is on a laptop
		// in a shop with other people in the room, and the address is the
		// member's own tier-2 data. A coach needs to answer "why did X not
		// get the reset link" — "No email address", "Not confirmed", or "Confirmed"
		// answers that without opening the database, and there is
		// deliberately no control here that could set or change an address
		// (a coach who could would be able to point it at their own inbox
		// and then use password reset).
		auto* const email_status = row->addNew<Wt::WText>();
		email_status->setStyleClass("user-row-email");
		email_status->setTextFormat(Wt::TextFormat::Plain);
		const auto email = m_users.email_for(user.id);
		if(email.address.empty())
		{
			email_status->setText("No email address");
		}
		else if(email.verified)
		{
			email_status->setText("Confirmed");
		}
		else
		{
			email_status->setText("Not confirmed");
		}

		// Role control: rendered on every row, including the acting user's
		// own and the last manage_users holder's. Unlike delete, there is no
		// row for which every possible choice fails — change_role's
		// last-manager guard only blocks a specific target (demoting the
		// last manager to a non-managing role); the row's current role is
		// always a safe no-op choice, and change_role does not refuse
		// self-targeting at all (only remove_user does). So omitting the
		// control anywhere would hide legitimate moves (e.g. the last
		// manager promoting themselves coach -> admin) to prevent nothing.
		auto* const role_picker = row->addNew<Wt::WComboBox>();
		role_picker->setId("role-select-" + std::to_string(user.id));
		// This list has no per-row column headers to associate a <label> with,
		// so an aria-label carries the name instead. Axe never scanned this
		// widget before Task 17 started signing an admin in for real, which is
		// how this went unnoticed: the widget was reviewed by eye, not by axe.
		role_picker->setAttributeValue("aria-label",
		                               Wt::WString::fromUTF8("Role for " + user.username));
		for(const auto r: auth::all_roles)
		{
			role_picker->addItem(std::string{auth::role_label(r)});
		}
		for(std::size_t i = 0; i < auth::all_roles.size(); ++i)
		{
			if(auth::all_roles[i] == user.user_role)
			{
				role_picker->setCurrentIndex(static_cast<int>(i));
				break;
			}
		}

		auto* const apply_role = row->addNew<Wt::WPushButton>("Change role");
		apply_role->setId("apply-role-" + std::to_string(user.id));
		apply_role->setStyleClass("button button-secondary apply-role");
		// Same reasoning as the role select's aria-label: on a roster of more
		// than one row, every "Change role" button otherwise shares the exact
		// same accessible name, and a screen-reader user tabbing the list
		// hears nothing that says which row they are on. The visible label
		// stays "Change role" — only the accessible name carries the row.
		apply_role->setAttributeValue("aria-label",
		                              Wt::WString::fromUTF8("Change role for " + user.username));
		// See the attendance-editor button: without JavaScript the browser
		// refuses this post over the create form's empty required Username.
		apply_role->setAttributeValue("formnovalidate", "formnovalidate");
		{
			const auto target = user.id;
			const auto label  = user.username;
			apply_role->clicked().connect([this, target, label, role_picker] {
				const auto index  = role_picker->currentIndex();
				const auto chosen = auth::all_roles.at(static_cast<std::size_t>(index < 0 ? 0 : index));

				switch(m_users.change_role(target, chosen, m_session.user_id))
				{
				case auth::admin_error::none:
					report("Changed the role for '" + label + "' to " +
					       std::string{auth::role_label(chosen)} + ".");
					break;
				case auth::admin_error::not_found:
					report("That account no longer exists.");
					break;
				case auth::admin_error::self_removal:
					// change_role never returns this — only remove_user does.
					// Kept so the switch stays exhaustive against admin_error,
					// which the two functions share.
					break;
				case auth::admin_error::last_manager:
					report("That is the last account that can manage users. Give someone else "
					       "the coach or admin role first before changing this one.");
					break;
				case auth::admin_error::corrupt_role_data:
					// The message this whole error value exists for. It reads
					// like a last-manager refusal from the outside, and
					// without naming the real cause a coach spends the next
					// hour looking for a manager who is not missing.
					report("That change was refused because at least one account's stored role is "
					       "not readable, so this site cannot tell how many people can still "
					       "manage users. Ask whoever maintains the database to check the role "
					       "column before changing this one.");
					break;
				case auth::admin_error::invalid_role:
					// Unreachable from this widget: the role picker is built
					// from auth::all_roles and guards currentIndex() < 0, so
					// it cannot offer a value user_db would refuse. Handled
					// for the same reason nested_transaction is.
					report("That role is not one this site recognises.");
					break;
				case auth::admin_error::not_permitted:
					// Two distinct causes collapse into one message on
					// purpose: the actor lacks manage_users, or is trying to
					// grant a capability they do not themselves hold.
					// user_db does not distinguish them in its return value
					// either, so a caller cannot use the response to probe
					// which one fired.
					report("You cannot make that change.");
					break;
				case auth::admin_error::nested_transaction:
					// Unreachable from this widget, which calls change_role
					// at the top level with no transaction of its own. Handled
					// anyway: an unhandled enumerator is a warning, and a
					// silent fall-through that reports nothing at all is
					// worse than a vague message.
					report("That change could not be completed. Please try again.");
					break;
				}
				build();
			});
		}

		// The edit_attendance grant (attendance spec §1). Admin-only, so the
		// control is drawn only for a viewer whose role is admin, and only on
		// the rows that may hold it — a control that can only fail is worse
		// than none. The viewer's role is the session's, refreshed on every
		// navigation; set_attendance_editor re-reads the actor's row anyway,
		// so a stale panel is refused, not obeyed.
		//
		// A button, not a checkbox: one press is one act, and a plain form
		// post carries it without JavaScript exactly as "Change role" does.
		if(m_session.user_role == auth::role::admin && auth::may_hold_attendance_grant(user.user_role))
		{
			auto* const state = row->addNew<Wt::WText>();
			state->setId("attendance-editor-state-" + std::to_string(user.id));
			state->setStyleClass("user-row-attendance");
			ui::set_plain_text(state, user.attendance_editor ? "Edits attendance" : "Does not edit attendance");

			const std::string verb   = user.attendance_editor ? "Remove attendance editing" : "Allow attendance editing";
			auto* const       toggle = row->addNew<Wt::WPushButton>(verb);
			toggle->setId("attendance-editor-" + std::to_string(user.id));
			toggle->setStyleClass("button button-secondary attendance-editor");
			toggle->setAttributeValue("aria-label", Wt::WString::fromUTF8(verb + " for " + user.username));
			// Without JavaScript every button on this panel is a submit of
			// the ONE page form, which also holds the create form's required
			// Username field — so the browser refuses the post over that empty
			// field and the press does nothing at all. The same fix, for the
			// same reason, as members_section's sign-in and reset buttons.
			toggle->setAttributeValue("formnovalidate", "formnovalidate");

			const auto target  = user.id;
			const auto label   = user.username;
			const bool granted = !user.attendance_editor;
			toggle->clicked().connect([this, target, label, granted] {
				if(m_users.set_attendance_editor(m_session.user_id, target, granted))
				{
					// An admin granting themselves gets it on this screen
					// now, not at the next navigation.
					if(target == m_session.user_id)
					{
						m_users.refresh_session(m_session);
					}
					report(granted ? "'" + label + "' can now edit attendance."
					               : "'" + label + "' can no longer edit attendance.");
				}
				else
				{
					// One sentence for every refusal: the viewer is no longer
					// an admin, or the account is gone or no longer a coach
					// or admin. The rebuild below shows which.
					report("You cannot change attendance editing for '" + label + "'.");
				}
				build();
			});
		}

		// The way to a student's attendance record (attendance spec §5),
		// including one with nothing on it yet, which the coach table never
		// lists: a correction for a student who never signed in at all
		// starts here.
		if(user.user_role == auth::role::student &&
		   auth::can(m_session.capabilities, auth::capability::view_attendance))
		{
			auto* const record = row->addNew<Wt::WAnchor>(
			  Wt::WLink{Wt::LinkType::InternalPath, attendance::record_path(user.id)});
			record->setId("attendance-record-" + std::to_string(user.id));
			record->setStyleClass("attendance-record-link");
			ui::set_plain_text(record, "Attendance record");
			record->setAttributeValue("aria-label", Wt::WString::fromUTF8("Attendance record for " + user.username));
		}

		build_number_field(row, user);

		// The password-reset path, and the only one there is: nobody can
		// change a password from inside the site, so a member who forgets
		// theirs is re-issued a claim link. README and known-issues have both
		// documented this procedure as "mint a fresh link from the Members
		// page" since before any control existed to do it — the function was
		// written and tested with no caller at all.
		//
		// Offered on every row, including the actor's own: an admin who
		// forgets their password needs this exactly as much as a member does,
		// and mint_claim_token grants no authority the target does not
		// already have, so there is no row where it can only fail (the reason
		// Delete is conditional above).
		auto* const reclaim = row->addNew<Wt::WPushButton>("New claim link");
		reclaim->setId("new-claim-link-" + std::to_string(user.id));
		reclaim->setStyleClass("button button-secondary new-claim-link");
		// Per-row accessible name, like every other control in this list. A
		// name shared across rows is a defect this branch has already fixed
		// once, on the role and delete controls just above.
		reclaim->setAttributeValue("aria-label",
		                           Wt::WString::fromUTF8("New claim link for " + user.username));
		// See the attendance-editor button: without JavaScript the browser
		// refuses this post over the create form's empty required Username.
		reclaim->setAttributeValue("formnovalidate", "formnovalidate");
		{
			const auto target = user.id;
			const auto label  = user.username;
			reclaim->clicked().connect([this, target, label] {
				const auto minted = m_users.mint_claim_token(target, m_session.user_id);
				if(minted.has_value())
				{
					// Surfaced through the same one-shot mechanism creation
					// uses, and for the same reason: the raw token exists only
					// in this response, so this render is the only chance
					// anyone has to read it.
					m_last_claim_path = std::string{paths::claim_prefix} + *minted;
					report("New claim link for '" + label +
					       "'. Copy it below — it is shown once, and it replaces any earlier link.");
				}
				else
				{
					// Nothing was minted, so nothing must be left on screen
					// from an earlier success — a stale link beside a failure
					// message reads as though this one worked.
					m_last_claim_path.clear();
					switch(minted.error())
					{
					case auth::admin_error::not_found:
						report("That account no longer exists.");
						break;
					case auth::admin_error::not_permitted:
						report("You no longer have permission to manage users.");
						break;
					case auth::admin_error::none:
					case auth::admin_error::self_removal:
					case auth::admin_error::last_manager:
					case auth::admin_error::nested_transaction:
					case auth::admin_error::corrupt_role_data:
					case auth::admin_error::invalid_role:
						// mint_claim_token returns none of these; the six
						// share admin_error with change_role and remove_user.
						break;
					}
				}
				build();
			});
		}

		// Self-removal is refused by user_db, so no button is offered for the
		// acting user's own row. Same for the last manage_users holder: a
		// control that can only fail is worse than no control. (This guard
		// is specific to remove_user; see the role control above for why
		// change_role does not need an equivalent.)
		const bool is_self = user.id == m_session.user_id;
		const bool is_last_manager =
		  auth::can(auth::capabilities_for(user.user_role), auth::capability::manage_users) &&
		  m_users.manager_count() <= 1;

		if(!is_self && !is_last_manager)
		{
			auto* const remove = row->addNew<Wt::WPushButton>("Delete");
			remove->setId("delete-user-" + std::to_string(user.id));
			remove->setStyleClass("button button-danger");
			// Same reasoning as "Change role" above: distinguishes this row's
			// button from every other row's identically-labelled "Delete".
			remove->setAttributeValue("aria-label", Wt::WString::fromUTF8("Delete " + user.username));
			// See the attendance-editor button: without JavaScript the browser
			// refuses this post over the create form's empty required Username.
			remove->setAttributeValue("formnovalidate", "formnovalidate");
			const auto target = user.id;
			const auto label  = user.username;
			remove->clicked().connect([this, target, label] {
				switch(m_users.remove_user(target, m_session.user_id))
				{
				case auth::admin_error::none:
					report("Deleted the account '" + label + "'.");
					break;
				case auth::admin_error::self_removal:
					report("You cannot delete your own account. Ask another coach or admin.");
					break;
				case auth::admin_error::last_manager:
					report("That is the last account that can manage users. Give someone else "
					       "the coach or admin role first.");
					break;
				case auth::admin_error::not_found:
					report("That account no longer exists.");
					break;
				case auth::admin_error::not_permitted:
					// Reachable only if this session's own authority changed
					// underneath it (e.g. a concurrent admin demoted them) —
					// the button was rendered on the assumption it still holds
					// manage_users. user_db is the actual boundary either way.
					report("You no longer have permission to manage users.");
					break;
				case auth::admin_error::nested_transaction:
					// As on the role control above: unreachable from here,
					// handled so the switch stays exhaustive and so a caller
					// that does nest gets a message rather than silence.
					report("That deletion could not be completed. Please try again.");
					break;
				}
				build();
			});
		}
	}
}

void user_admin_widget::build_number_field(Wt::WContainerWidget* row, const auth::user_entry& user)
{
	// The attendance number the door terminal knows this student by
	// (attendance spec §1-2). Only on student rows — only a student can hold
	// one — and only for a viewer holding edit_attendance. A per-person
	// grant, so the session's capability set is what says so here; the
	// handler re-reads it before writing.
	if(m_attendance == nullptr || user.user_role != auth::role::student ||
	   !auth::can(m_session.capabilities, auth::capability::edit_attendance))
	{
		return;
	}

	const auto id      = std::to_string(user.id);
	const auto current = m_attendance->number_of(user.id);

	auto* const label = row->addNew<Wt::WLabel>("Attendance number");
	label->setStyleClass("attendance-number-label");
	auto* const field = row->addNew<Wt::WLineEdit>(Wt::WString::fromUTF8(current.value_or("")));
	field->setId("attendance-number-" + id);
	field->setStyleClass("attendance-number");
	label->setBuddy(field);
	// The visible label is the same on every row; the accessible name says
	// whose number it is, like every other control in this list.
	field->setAttributeValue("aria-label", Wt::WString::fromUTF8("Attendance number for " + user.username));
	field->setAttributeValue("inputmode", "numeric");
	field->setAttributeValue("autocomplete", "off");
	// No maxlength: a pasted nine-digit number cut to eight would be saved as
	// somebody's real number. assign_number refuses it with a sentence instead.

	auto* const save = row->addNew<Wt::WPushButton>("Save number");
	save->setId("attendance-number-save-" + id);
	save->setStyleClass("button button-secondary attendance-number-save");
	save->setAttributeValue("aria-label", Wt::WString::fromUTF8("Save attendance number for " + user.username));
	// See the attendance-editor button: without JavaScript the browser
	// refuses this post over the create form's empty required Username.
	save->setAttributeValue("formnovalidate", "formnovalidate");

	const auto target = user.id;
	const auto name   = user.username;
	save->clicked().connect([this, target, name, field] {
		// Read before anything else and before build() destroys the field.
		const auto typed = text::trim_copy(field->valueText().toUTF8());

		// The grant re-read from the viewer's row, not the session's copy: a
		// panel left open after an admin removed it must be refused, not
		// obeyed (attendance spec, Review Focus 4). This read only picks the
		// sentence; the store asks again inside the write's lock, which is
		// what closes a removal landing between this check and the write.
		const auto actor = m_session.user_id;
		if(!m_users.is_attendance_editor(actor))
		{
			report(std::string{attendance::numbers_refused});
			build();
			return;
		}

		if(typed.empty())
		{
			// An emptied field is how a number is taken away.
			if(!m_attendance->number_of(target).has_value())
			{
				report("'" + name + "' has no attendance number.");
			}
			else if(const auto refused = m_attendance->remove_number_as(actor, target); refused.has_value())
			{
				report(*refused);
			}
			else
			{
				report("Removed the attendance number from '" + name + "'.");
			}
		}
		else if(const auto refused = m_attendance->assign_number_as(actor, target, typed); refused.has_value())
		{
			report(*refused);
		}
		else
		{
			report("'" + name + "' now has attendance number " + typed + ".");
		}
		build();
	});
}

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session,
                                                    const std::string& site_url, attendance::attendance_db* attendance)
{
	return std::make_unique<user_admin_widget>(users, session, site_url, attendance);
}
