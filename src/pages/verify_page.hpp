#pragma once

#include <Wt/WContainerWidget.h>

#include <string>

#include "auth/user_db.hpp"

// The page behind an email verification link.
//
// Deliberately shaped like claim_page: it redeems on CONSTRUCTION and then
// renders what happened, because there is nothing for the person to do here
// beyond arriving. An invalid link renders an explanation rather than a 404 —
// whoever followed it did nothing wrong, and a 404 reads as "this site is
// broken".
//
// It prints neither the token nor the address. The token is a capability, and
// echoing it puts it in browser history and in any screenshot; the address is
// person-identifying data the reader already knows.
class verify_page: public Wt::WContainerWidget
{
public:
	verify_page(const std::string& raw_token, auth::user_db& users);
};
