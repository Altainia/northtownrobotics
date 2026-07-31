#include "not_found_page.hpp"

#include <Wt/WAnchor.h>
#include <Wt/WLink.h>
#include <Wt/WText.h>

not_found_page::not_found_page()
{
	setStyleClass("section section-text");

	auto* const heading = addNew<Wt::WText>("Page not found");
	heading->setInline(false);
	heading->setHtmlTagName("h1");

	addNew<Wt::WText>("<p>Sorry, we could not find that page.</p>", Wt::TextFormat::XHTML)->setInline(false);
	addNew<Wt::WAnchor>(Wt::WLink{Wt::LinkType::InternalPath, "/"}, "Return to the home page");
}
