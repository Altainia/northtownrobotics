#pragma once

#include <Wt/WWidget.h>

#include <memory>
#include <string>
#include <vector>

#include "content/event.hpp"
#include "widgets/render_context.hpp"

namespace admin
{
	// The events screen: every event, past ones included.
	//
	// load_events_all() rather than load_upcoming_events(). /upcoming-events
	// filters to the future; an editor that did the same would make an event
	// with a typo in its date uneditable the moment that wrong date passed —
	// and a date typo is the single most likely reason to open this screen.
	std::unique_ptr<Wt::WWidget> make_event_list(const render_context& ctx);

	// One event's editor, on drafts (as make_sponsor_editor's, with no image):
	// Save draft, Preview (/admin/events/<id>/preview), Publish…, Discard
	// draft…, Unpublish… and Delete event…. Form id event-editor-form. Null
	// for an unknown id, which routing turns into the site's 404.
	std::unique_ptr<Wt::WWidget> make_event_editor(long long id, const render_context& ctx);

	// The revision summary: which fields a save actually changed.
	// `also`: what changed besides the fields (a publish's "gallery"),
	// named after them.
	std::string describe_event_change(const event_entry& before, const event_entry& after,
	                                  const std::vector<std::string>& also = {});
} // namespace admin
