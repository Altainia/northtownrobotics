#pragma once

#include <Wt/WDateTime.h>

#include <cstddef>
#include <string>
#include <vector>

// One new contact message as the notification bell shows it: subject and
// arrival time only, never the sender. The bell sits in the site header on
// every page, so it carries the minimum (sub-project 11's spec, §3).
//
// Its own header, outside src/contact, so src/tasks/notification_badge can
// take a source of these without depending on contact_db. contact_db's
// newest_new_for returns these directly, selecting only these three columns.
struct contact_notice
{
	long long     id{0};
	std::string   subject;
	// UTC, as contact_submission.received_at is stored.
	Wt::WDateTime received_at;
};

// What the bell's contact source answers on every page: the viewer's
// uncapped count of new messages (contact_db::new_count_for), for the number
// and the spoken name, and only the newest few as rows, for the panel. The
// two are separate so the bell never loads every new message to count them.
struct contact_notices
{
	std::size_t                 total{0};
	std::vector<contact_notice> newest;
};
