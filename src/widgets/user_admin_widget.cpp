#include "user_admin_widget.hpp"

#include <Wt/WLineEdit.h>
#include <Wt/WPushButton.h>

#include <string>

#include "form_field.hpp"
#include "paths.hpp"

user_admin_widget::user_admin_widget(auth::user_db& users, auth::session_data& session):
  m_users{users}, m_session{session}
{
	setStyleClass("user-admin");

	auto* const heading = addNew<Wt::WText>("Accounts");
	heading->setInline(false);
	heading->setHtmlTagName("h3");

	m_summary = add_error_summary(this, "user-admin-summary");
	m_body    = addNew<Wt::WContainerWidget>();
	build();
}

void user_admin_widget::report(const std::string& message)
{
	// Format before text: setText() sanitises as XHTML while the format is
	// still the default, and these messages can carry a person-typed
	// username (e.g. "Deleted the account 'alice'.") — the same ordering
	// hazard already recorded against the display name in Task 11.
	m_summary->setTextFormat(Wt::TextFormat::Plain);
	m_summary->setText(Wt::WString::fromUTF8(message));
	m_summary->show();
	m_summary->setFocus();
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
			case auth::create_error::none:
				break;
			}
			return;
		}

		// The raw token exists only in this response: the database holds its
		// hash. Showing it is not a convenience — it is the only chance
		// anyone has to read it.
		m_last_claim_path = std::string{paths::claim_prefix} + created->claim_token;
		build();
	});

	if(!m_last_claim_path.empty())
	{
		auto* const link = form->addNew<Wt::WText>();
		link->setInline(false);
		link->setStyleClass("claim-link");
		link->setTextFormat(Wt::TextFormat::Plain);
		link->setText(Wt::WString::fromUTF8(
		  "Account created. Give this link to the member — it works once and expires in 7 days: " +
		  m_last_claim_path));
		// Announced, because it appears without a page change and is the one
		// piece of text on this panel that cannot be recovered if missed.
		link->setAttributeValue("role", "status");
		link->setAttributeValue("aria-live", "polite");
	}
}

void user_admin_widget::build_user_list(Wt::WContainerWidget* parent)
{
	auto* const list = parent->addNew<Wt::WContainerWidget>();
	list->setStyleClass("user-list");
	list->setHtmlTagName("ul");

	for(const auto& user: m_users.list_users())
	{
		auto* const row = list->addNew<Wt::WContainerWidget>();
		row->setHtmlTagName("li");
		row->setStyleClass("user-row");

		auto* const name = row->addNew<Wt::WText>();
		name->setStyleClass("user-row-name");
		// Plain: a display name is text a person typed.
		name->setTextFormat(Wt::TextFormat::Plain);
		name->setText(Wt::WString::fromUTF8(user.username + " — " + user.display_name));

		auto* const role_text = row->addNew<Wt::WText>();
		role_text->setStyleClass("user-row-role");
		role_text->setText(Wt::WString::fromUTF8(std::string{auth::role_label(user.user_role)}));

		if(!user.has_password)
		{
			auto* const pending = row->addNew<Wt::WText>("claim link not yet used");
			pending->setStyleClass("user-row-pending");
		}

		// Self-removal is refused by user_db, so no button is offered for the
		// acting user's own row. Same for the last manage_users holder: a
		// control that can only fail is worse than no control.
		const bool is_self = user.id == m_session.user_id;
		const bool is_last_manager =
		  auth::can(auth::capabilities_for(user.user_role), auth::capability::manage_users) &&
		  m_users.manager_count() <= 1;

		if(!is_self && !is_last_manager)
		{
			auto* const remove = row->addNew<Wt::WPushButton>("Delete");
			remove->setId("delete-user-" + std::to_string(user.id));
			remove->setStyleClass("button button-danger");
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
				}
				build();
			});
		}
	}
}

std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session)
{
	return std::make_unique<user_admin_widget>(users, session);
}
