#pragma once

#include <Wt/WContainerWidget.h>

#include <memory>

#include "auth/session_data.hpp"
#include "auth/user_db.hpp"

// The account-administration panel, rendered only for a session holding
// manage_users. Task 12 fills this in; it exists now so the members gate has
// something to delegate to.
std::unique_ptr<Wt::WWidget> make_user_admin_widget(auth::user_db& users, auth::session_data& session);
