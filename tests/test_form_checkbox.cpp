#include <Wt/Http/Request.h>
#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WCheckBox.h>
#include <Wt/WContainerWidget.h>

#include <catch2/catch_test_macros.hpp>
#include <vector>

#include "widgets/form_checkbox.hpp"

// ui::form_checkbox's setFormData, called the way WebSession::propagateFormValues
// calls it. A plain HTML form post sends nothing for an unticked box, which is
// the empty FormData below; with JavaScript, Wt sends "0" or "1" for every box.
namespace
{
	// setFormData, FormData and propagateRenderOk are protected; these make
	// them callable, and change nothing else. rendered() is the render that put
	// the box in front of the visitor: until then, Wt keeps a server-side change
	// and ignores the post.
	template<typename Box>
	struct probe_of: Box
	{
		void post(const Wt::Http::ParameterValues& values)
		{
			const std::vector<Wt::Http::UploadedFile> no_files{};
			this->setFormData(typename Box::FormData{values, no_files});
		}
		void rendered() { this->propagateRenderOk(true); }
	};
	using probe      = probe_of<ui::form_checkbox>;
	using bare_probe = probe_of<Wt::WCheckBox>;

	const Wt::Http::ParameterValues nothing_posted{};
	const Wt::Http::ParameterValues ticked_posted{"on"};
}

TEST_CASE("form_checkbox: without JavaScript, a box left out of the post is unticked", "[form_checkbox]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	auto* const box = app.root()->addNew<probe>();
	box->setChecked(true);
	box->rendered();
	box->post(nothing_posted);
	CHECK_FALSE(box->isChecked());
}

TEST_CASE("form_checkbox: without JavaScript, a ticked box posted as ticked stays ticked", "[form_checkbox]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	auto* const box = app.root()->addNew<probe>();
	box->rendered();
	box->post(ticked_posted);
	CHECK(box->isChecked());
}

TEST_CASE("form_checkbox: with JavaScript, an empty post changes nothing, as Wt's own box", "[form_checkbox]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(true);
	Wt::WApplication app{env};

	auto* const box = app.root()->addNew<probe>();
	box->setChecked(true);
	box->rendered();
	box->post(nothing_posted);
	CHECK(box->isChecked());
}

TEST_CASE("form_checkbox: a tick set on the server since the last render is not overwritten", "[form_checkbox]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	auto* const box = app.root()->addNew<probe>();
	box->rendered();
	box->setChecked(true);
	box->post(nothing_posted);
	CHECK(box->isChecked());
}

TEST_CASE("form_checkbox: the bug it exists for — Wt's own box ignores an un-tick without JavaScript",
          "[form_checkbox]")
{
	Wt::Test::WTestEnvironment env;
	env.setAjax(false);
	Wt::WApplication app{env};

	auto* const box = app.root()->addNew<bare_probe>();
	box->setChecked(true);
	box->rendered();
	box->post(nothing_posted);
	CHECK(box->isChecked());
}
