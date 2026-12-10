#pragma once

#include <Wt/WAnchor.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WWidget.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

#include "nav_model.hpp"
#include "theme.hpp"

// The page chrome: skip link, header, navigation, <main>, footer.
// Every page renders inside content().
class site_shell: public Wt::WContainerWidget
{
public:
	// `theme_choice` is the session-start choice from the visitor's cookie;
	// it marks the footer's theme switch once and is not consulted again.
	explicit site_shell(std::vector<nav_item> items, theme::choice theme_choice);

	// The header's second landmark, <nav aria-label="Member">, after the public
	// menu and outside it: where controls for a signed-in visitor go.
	//
	// Deliberately empty and opaque here: site_shell renders every page on this
	// site, including public ones, and giving it a session and a task_db would
	// put a tasks query on the home page and the contact form. northtown_app
	// knows the session and fills it in. It is hidden until show_member_area(true),
	// so a signed-out visitor's screen reader announces no empty landmark.
	Wt::WContainerWidget* member_area() { return m_member_area; }

	void show_member_area(bool shown);

	// The member area's counterpart to set_active: marks the member link
	// whose internal path is `path` with aria-current="page", and one whose
	// path `path` is beneath (/tasks for /tasks/archive) with "true" -- the
	// current item of the set, since that link's own page is not the one
	// shown. Every other member link gets "false". Call on every navigation,
	// after the area is (re)built; a link added since carries no attribute
	// until then, which is read as "false".
	void set_member_active(const std::string& path);

	// The <main> landmark. Page controllers add their sections here.
	Wt::WContainerWidget* content() { return m_main; }

	// Marks one nav link as the current page (aria-current="page").
	void set_active(const std::string& slug);

	// The text of the nav link for `slug`: `label`, or with none, the label
	// the page table gave it. "My account" on the members page while signed
	// in, whatever its admin-edited label. Changes in place, so a sign-in on
	// the page relabels the link without a reload. No such link, no change.
	void set_nav_label(const std::string& slug, const std::optional<std::string>& label);

	// Replaces the public nav's links with `items` (drafts spec §8: after a
	// page is published, unpublished or deleted, from nav::build of the
	// published pages). The current-page marker and any set_nav_label
	// relabelling carry over to the new links.
	void set_items(std::vector<nav_item> items);

private:
	void build_links();

	std::vector<nav_item> m_items;
	// The public nav's <ul>, rebuilt by set_items.
	Wt::WContainerWidget* m_list{nullptr};
	// What set_active and set_nav_label last said, so a rebuild keeps both.
	std::string                        m_active;
	std::map<std::string, std::string> m_label_overrides;
	Wt::WContainerWidget*              m_main{nullptr};
	Wt::WContainerWidget*              m_member_area{nullptr};
	std::vector<Wt::WAnchor*>          m_links;
	// The footer's Dark · Auto · Light switch (widgets/theme_switch.hpp).
	Wt::WContainerWidget* m_theme_switch{nullptr};
};
