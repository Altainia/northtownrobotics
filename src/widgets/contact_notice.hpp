#pragma once

#include <Wt/WDateTime.h>

#include <string>

// One new contact message as the notification bell shows it: subject and
// arrival time only, never the sender. The bell sits in the site header on
// every page, so it carries the minimum (sub-project 11's spec, §3).
//
// Its own header, outside src/contact, so src/tasks/notification_badge can
// take a source of these without depending on contact_db: northtown_app maps
// contact_db::new_for into this.
struct contact_notice
{
	long long     id{0};
	std::string   subject;
	Wt::WDateTime received_at;
};
