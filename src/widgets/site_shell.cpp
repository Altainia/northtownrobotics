#include "site_shell.hpp"

#include <Wt/WApplication.h>
#include <Wt/WLineEdit.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

#include "build_version.hpp"
#include "theme_switch.hpp"
#include "widgets/button.hpp"
#include "widgets/confirm_popup.hpp"
#include "widgets/form_actions.hpp"
#include "widgets/form_field.hpp"
#include "widgets/modal_dialog.hpp"
#include "widgets/toast.hpp"
#include "widgets/ui_text.hpp"

namespace
{
	Wt::WContainerWidget* add_landmark(Wt::WContainerWidget* parent, const std::string& tag, const std::string& css)
	{
		auto* const el = parent->addNew<Wt::WContainerWidget>();
		el->setHtmlTagName(tag);
		el->setStyleClass(css);
		return el;
	}
} // namespace

site_shell::site_shell(std::vector<nav_item> items, theme::choice theme_choice): m_items{std::move(items)}
{
	setStyleClass("site");

	// The skip link must be the first focusable element on the page.
	//
	// A plain URL link, NOT LinkType::InternalPath. "#main-content" is a
	// same-page fragment, not one of Wt's internal routes; routing it through
	// appendInternalPath() makes the emitted href depend on whether pretty or
	// ugly internal paths are active, and in the pretty case it strips the
	// leading '#' and emits "/main-content" — a route, not an anchor. The site
	// must work without JavaScript, so the served href has to be correct on its
	// own rather than relying on nav.js to intercept the click.
	auto* const skip = addNew<Wt::WAnchor>(Wt::WLink{"#main-content"}, "Skip to content");
	skip->setStyleClass("skip-link");

	auto* const header = add_landmark(this, "header", "site-header");

	auto* const brand =
	  header->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, "/"}, "Northtown Robotics");
	brand->setStyleClass("site-brand");

	// The toggle is inert without JavaScript; resources/js/nav.js marks the nav
	// collapsible on load, so the menu is visible by default when JS is absent.
	auto* const toggle = ui::add_family_button(header, "Menu", ui::button_family::toggle_header);
	toggle->setId("nav-toggle");
	toggle->setAttributeValue("aria-expanded", "false");
	toggle->setAttributeValue("aria-controls", "site-nav");
	toggle->setAttributeValue("hidden", "hidden");

	auto* const navigation = add_landmark(header, "nav", "site-nav");
	navigation->setId("site-nav");
	navigation->setAttributeValue("aria-label", "Main");

	m_list = navigation->addNew<Wt::WContainerWidget>();
	m_list->setHtmlTagName("ul");
	build_links();

	// A separate landmark, not part of #site-nav: it must stay visible beside
	// the Menu toggle at narrow widths, and it holds nothing public.
	m_member_area = add_landmark(header, "nav", "member-area");
	m_member_area->setAttributeValue("aria-label", "Member");
	m_member_area->hide();

	// The toast area (widgets/toast.hpp): every confirmation of an action
	// taken. Built here, on every page's full render, so its live region
	// exists before anything is said in it (one that arrives holding its words
	// is often not read); resources/js/toast.js shows, times and dismisses the
	// toasts at the foot of the screen, and lifts the area into an open
	// popup's top layer. It sits before <main> for a browser without scripts,
	// where a toast is drawn in the page's flow (_toast.scss) rather than over
	// the controls at the foot of the screen, and is seen where the page opens.
	addNew<ui::toast_area>();

	m_main = add_landmark(this, "main", "site-main");
	m_main->setId("main-content");
	// Focusable by script so the skip link moves focus, but not in tab order.
	m_main->setAttributeValue("tabindex", "-1");

	auto* const footer = add_landmark(this, "footer", "site-footer");
	footer->addNew<Wt::WText>("Northtown Robotics &mdash; Team 5098 STING-R, North Kansas City High School");

	// "Discard what you've entered?" for leaving a page with unsaved typing:
	// resources/js/form_dirty.js holds the link or the Back, opens this, and
	// follows or steps back on Discard. Built here, on every page's full
	// render, because Wt 4.15 cannot create a <dialog> in an Ajax update and
	// any page may grow a dirty editor later in the session. Built by the
	// confirmation's own code (ui::add_scripted_question), so it is a
	// confirm_popup question in every respect but who opens it: the script
	// opens and closes it alone, the server never hears of it, and its
	// buttons have no server half (data-leave-action, answered from the
	// document). It has no fields, so closing it never asks its own close
	// question; Escape, Close and a click outside are Keep editing.
	const auto leave = ui::add_scripted_question(this, "leave-dialog",
	                                             ui::scripted_question{
	                                               .question     = "Discard what you've entered?",
	                                               .safe_label   = "Keep editing",
	                                               .safe_id      = "leave-keep",
	                                               .action_label = "Discard",
	                                               .action_id    = "leave-discard",
	                                             });
	leave.safe->setAttributeValue("data-leave-action", "keep");
	leave.action->setAttributeValue("data-leave-action", "discard");

	// The Markdown toolbar's Link (ui::md_editor): the text and the address,
	// opened, checked and answered by resources/js/md_editor.js alone, which
	// puts "[text](address)" into the field. Built here for the leave
	// popup's reason: any page may grow a Markdown field in an Ajax update,
	// and a <dialog> cannot be created in one. Cancel is a close request, as
	// the popup's own Close is, so dialog.js asks before discarding typing.
	auto* const link_dialog = addNew<ui::modal_dialog>("link-dialog", "Insert a link");
	auto* const link_body   = link_dialog->content();
	link_body->setStyleClass("modal-dialog-body link-dialog-body");
	const auto link_text = add_form_field(link_body, "link-text", "Text", std::make_unique<Wt::WLineEdit>(), false);
	link_text.control->setAttributeValue("autocomplete", "off");
	const auto link_address =
	  add_form_field(link_body, "link-address", "Address", std::make_unique<Wt::WLineEdit>(), false);
	link_address.control->setAttributeValue("inputmode", "url");
	link_address.control->setAttributeValue("autocomplete", "off");
	link_address.control->setAttributeValue("spellcheck", "false");
	// The refusal is said as it is written: Enter in the field leaves the
	// focus where it was, so focusing the field again would not say it.
	link_address.error->setAttributeValue("role", "alert");
	auto* const link_actions = ui::add_form_actions(link_body);
	auto* const link_cancel  = ui::add_button(link_actions, "Cancel", ui::button_kind::secondary, "link-cancel");
	link_cancel->setAttributeValue("type", "button");
	link_cancel->setAttributeValue("data-dialog-action", "request-close");
	auto* const link_insert = ui::add_button(link_actions, "Insert link", ui::button_kind::primary, "link-insert");
	link_insert->setAttributeValue("type", "button");
	link_insert->setAttributeValue("data-link-action", "insert");

	// Built ONCE, marked with the session-start choice, and from then on only
	// re-pointed: each internal path change updates the three hrefs' `return`
	// and nothing else. Rebuilding the links, or re-setting aria-current from
	// theme_choice, would undo a switch theme.js has made since -- the server
	// never hears about a scripted switch, so its choice is stale after one.
	//
	// `return` is the internal path alone. This app keeps no state in a query
	// string (Wt's internal paths carry none), so there is none to preserve.
	auto* const app = Wt::WApplication::instance();
	m_theme_switch  = footer->addWidget(ui::make_theme_switch(theme_choice, app->internalPath()));
	app->internalPathChanged().connect(this,
	                                   [this, app] { ui::set_theme_return(m_theme_switch, app->internalPath()); });

	// First, before anything can set an internal path: Wt's history push
	// leaves a '?', '#' or '\' of one unencoded in the address bar
	// (resources/js/history_path.js has the detail).
	app->require("/js/history_path.js?v=" BUILD_VERSION);
	app->require("/js/nav.js?v=" BUILD_VERSION);
	app->require("/js/theme.js?v=" BUILD_VERSION);
	// What a field holds and when it differs from its baseline: dialog.js and
	// form_dirty.js both ask it, so it comes before either.
	app->require("/js/field_value.js?v=" BUILD_VERSION);
	// ui::modal_dialog's browser half. modal_dialog requires it too; loaded
	// here as well so it is in place before the first popup opens.
	app->require("/js/dialog.js?v=" BUILD_VERSION);
	// The tick (northtown_app's ntrLiveTick): with the page, so its
	// XMLHttpRequest count is in place before the first press is sent.
	app->require("/js/live_updates.js?v=" BUILD_VERSION);
	// The upload form's file preview. upload_form requires it too, but a
	// script first required inside a response holds that whole response back
	// until it has loaded, and a later response (a search typed at once) can
	// then be applied first and overwritten by the late one. Loading it with
	// the page keeps every response synchronous.
	app->require("/js/upload_preview.js?v=" BUILD_VERSION);
	// The browser half of ui::shrink_before_upload (upload_send.hpp), with
	// the page for the same reason: first required inside the response that
	// builds a task's attachment form, it broke that response's scripts.
	app->require("/js/upload_shrink.js?v=" BUILD_VERSION);
	// The assignee picker's floating matches, for the same reason: the
	// picker requires it too, but first required inside the response to a
	// keystroke it would hold that response back.
	app->require("/js/assignee_picker.js?v=" BUILD_VERSION);
	// ui::in_session's click handler (page_link.hpp), with the page for the
	// same reason.
	app->require("/js/in_session.js?v=" BUILD_VERSION);
	// Copy buttons (the claim link's), with the page for the same reason.
	app->require("/js/copy_link.js?v=" BUILD_VERSION);
	// An editor's "nothing unsaved" marking (the page editor's bar, and the
	// Leave page? prompt), with the page for the same reason. After
	// in_session.js, whose links it may stop first.
	app->require("/js/form_dirty.js?v=" BUILD_VERSION);
	// Saving as you go in the drafted editors (admin::working_form), with the
	// page for the same reason; form_dirty.js asks it for its reduced guard.
	app->require("/js/working_copy.js?v=" BUILD_VERSION);
	// Dragging a task board card between columns (board_view's ntrBoardDrop).
	app->require("/js/board_drag.js?v=" BUILD_VERSION);
	// The drag gesture the four below are configurations of
	// (window.ntrDragGesture); before them, which register with it as they load.
	app->require("/js/drag_gesture.js?v=" BUILD_VERSION);
	// Dragging an album photo to a new place (album_drop_bridge's ntrAlbumDrop).
	app->require("/js/album_drag.js?v=" BUILD_VERSION);
	// Dragging a person's card within its grid (people_drop_bridge's
	// ntrPeopleDrop).
	app->require("/js/people_drag.js?v=" BUILD_VERSION);
	// A page editor's sections: dragging one by its bar
	// (section_list_bridge's ntrSectionDrop), every open and close reported
	// (ntrSectionToggle; a documents heading's fold too, ntrHeadingToggle:
	// the site's one toggle listener) and the bar following its Heading field.
	app->require("/js/section_drag.js?v=" BUILD_VERSION);
	// Dragging a team document by its grip, within its heading or to another,
	// or lifting it with Space or Enter (documents_drop_bridge's
	// ntrDocumentsDrop).
	app->require("/js/documents_drag.js?v=" BUILD_VERSION);
	// Dragging a page by its grip on the Pages list, which sets the menu's
	// order, or lifting it with Space or Enter (pages_drop_bridge's
	// ntrPagesDrop). After documents_drag.js, whose geometry it shares.
	app->require("/js/pages_drag.js?v=" BUILD_VERSION);
	// Dragging a sponsor by its grip on the Sponsors list, which sets its
	// order within its tier, or lifting it with Space or Enter
	// (sponsors_drop_bridge's ntrSponsorsDrop). After documents_drag.js, whose
	// geometry it shares.
	app->require("/js/sponsors_drag.js?v=" BUILD_VERSION);
	// Dragging a heading by its grip on the Documents tab, its documents with
	// it, or lifting it with Space or Enter (documents_drop_bridge's
	// ntrHeadingsDrop; its folds reported through section_drag.js's toggle
	// listener). After documents_drag.js, whose geometry it shares.
	app->require("/js/document_headings_drag.js?v=" BUILD_VERSION);
	// A task's checklists: Enter adds an item or saves an edit, Escape cancels
	// one (tasks/checklist_panel.cpp). With the page, since the quick look's
	// panel arrives in an Ajax update.
	app->require("/js/checklist.js?v=" BUILD_VERSION);
	// An editor opened from a "Used in" link scrolled to the use and
	// highlighted (the fragment names it), with the page for the same reason.
	app->require("/js/scroll_to_use.js?v=" BUILD_VERSION);
	// An optional part's box clearing its fields (the event editor's All
	// day, Has an end time and Ends on a later day), with the page for the
	// same reason.
	app->require("/js/part_toggle.js?v=" BUILD_VERSION);
	// The Markdown fields' toolbar, tabs and link popup (ui::md_editor),
	// with the page for the same reason.
	app->require("/js/md_editor.js?v=" BUILD_VERSION);
	// The @mention suggestions of a field marked data-mention-roster (the
	// comment box, a comment's edit form, the archive reason). After
	// md_editor.js, whose apply() inserts a chosen name.
	app->require("/js/mention_suggest.js?v=" BUILD_VERSION);
	// A gallery strip's Previous and Next (widgets/gallery.hpp), with the
	// page for the same reason: they arrive with the Ajax upgrade.
	app->require("/js/gallery_strip.js?v=" BUILD_VERSION);
	// The Documents form's Title from the chosen file and its All / None buttons.
	app->require("/js/document_form.js?v=" BUILD_VERSION);
	// The toasts (ui::toast_area): their timers, pause, Escape and X, and the
	// lift into an open popup's top layer.
	app->require("/js/toast.js?v=" BUILD_VERSION);
}

void site_shell::build_links()
{
	m_list->clear();
	m_links.clear();
	for(const auto& item: m_items)
	{
		auto* const li = m_list->addNew<Wt::WContainerWidget>();
		li->setHtmlTagName("li");

		const std::string path = item.slug == "home" ? "/" : "/" + item.slug;
		auto* const       link = li->addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, path});
		link->setAttributeValue("data-slug", item.slug);
		// Plain: the page table's label is whatever an editor typed.
		const auto relabelled = m_label_overrides.find(item.slug);
		ui::set_plain_text(link, relabelled != m_label_overrides.end() ? relabelled->second : item.label);
		m_links.push_back(link);
	}
}

void site_shell::set_items(std::vector<nav_item> items)
{
	m_items = std::move(items);
	build_links();
	set_active(m_active);
}

void site_shell::show_member_area(bool shown)
{
	m_member_area->setHidden(!shown);
}

void site_shell::set_active(const std::string& slug)
{
	m_active = slug;
	for(auto* const link: m_links)
	{
		if(link->attributeValue("data-slug") == slug)
		{
			link->setAttributeValue("aria-current", "page");
			link->addStyleClass("is-active");
		}
		else
		{
			// "false", not "": Wt's setAttributeValue writes the attribute
			// verbatim rather than removing it on an empty value, and
			// aria-current="" is not a member of that attribute's enumerated
			// value space. axe-core's aria-valid-attr-value rule flags it.
			link->setAttributeValue("aria-current", "false");
			link->removeStyleClass("is-active");
		}
	}
}

void site_shell::set_nav_label(const std::string& slug, const std::optional<std::string>& label)
{
	if(label.has_value())
	{
		m_label_overrides[slug] = *label;
	}
	else
	{
		m_label_overrides.erase(slug);
	}
	for(std::size_t i = 0; i < m_links.size() && i < m_items.size(); ++i)
	{
		if(m_items[i].slug == slug)
		{
			// Plain: the page table's label is whatever an editor typed.
			ui::set_plain_text(m_links[i], label.value_or(m_items[i].label));
		}
	}
}

void site_shell::set_member_active(const std::string& path)
{
	for(auto* const child: m_member_area->children())
	{
		auto* const link = dynamic_cast<Wt::WAnchor*>(child);
		if(link == nullptr || link->link().type() != Wt::LinkType::InternalPath)
		{
			continue;
		}
		const auto& target = link->link().internalPath().toUTF8();
		// A target may end in its own slash ("/attendance/"); what lies
		// under it starts with that, not with a second one.
		const auto under = target.ends_with('/') ? target : target + "/";
		if(path == target)
		{
			link->setAttributeValue("aria-current", "page");
		}
		else if(path.starts_with(under))
		{
			link->setAttributeValue("aria-current", "true");
		}
		else
		{
			// "false", not "": see set_active.
			link->setAttributeValue("aria-current", "false");
		}
	}
}
