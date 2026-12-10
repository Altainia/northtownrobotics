#include <Wt/Test/WTestEnvironment.h>
#include <Wt/WApplication.h>
#include <Wt/WContainerWidget.h>
#include <Wt/WText.h>

#include <catch2/catch_test_macros.hpp>
#include <string>

#include "admin/upload_form.hpp"
#include "admin_test_fixture.hpp"
#include "media/image_shrink.hpp"
#include "request_limit_guard.hpp"
#include "widgets/upload_send.hpp"

namespace
{
	constexpr std::int64_t mb = 1024 * 1024;

	// Every WText's text under `root`, joined.
	std::string all_text(Wt::WWidget& root)
	{
		std::string out;
		if(auto* const text = dynamic_cast<Wt::WText*>(&root))
		{
			out += text->text().toUTF8() + "\n";
		}
		if(auto* const container = dynamic_cast<Wt::WContainerWidget*>(&root))
		{
			for(auto* const child: container->children())
			{
				out += all_text(*child);
			}
		}
		return out;
	}
} // namespace

TEST_CASE("the stated upload limit is the smaller of the shrinker's and what the server accepts", "[upload_form]")
{
	test_support::request_limit_guard guard;

	// A 12 MB request size, less the 2 MB kept for the request's other parts.
	media::set_max_request_bytes(12 * mb);
	CHECK(media::stated_upload_limit_bytes() == 10 * mb);
	// The template's 50 MB: the shrinker's own 40 MB is the smaller.
	media::set_max_request_bytes(50 * mb);
	CHECK(media::stated_upload_limit_bytes() == 40 * mb);
	// Never below 1 MB, however small the server's size.
	media::set_max_request_bytes(2 * mb);
	CHECK(media::stated_upload_limit_bytes() == 1 * mb);
}

TEST_CASE("the upload help text says the true limit", "[upload_form]")
{
	Wt::Test::WTestEnvironment        environment;
	Wt::WApplication                  app{environment};
	test_support::request_limit_guard guard;

	media::set_max_request_bytes(12 * mb);
	Wt::WContainerWidget host;
	admin::add_upload_rules(&host);
	const auto said = all_text(host);
	INFO(said);
	CHECK(said.find("up to 10 MB") != std::string::npos);
	CHECK(said.find("40 MB") == std::string::npos);
}

TEST_CASE("an upload's progress is announced when it starts and when it ends, never at each percent",
          "[upload_form][progress]")
{
	Wt::Test::WTestEnvironment environment; // scripts on, as a test environment starts
	Wt::WApplication           app{environment};

	auto* const progress = app.root()->addNew<ui::upload_progress>("upload");
	CHECK(progress->status_text().empty());
	CHECK(progress->percent() == -1);

	progress->start();
	CHECK(progress->status_text() == "Sending…");
	CHECK(progress->percent() == 0);

	// The bar follows the bytes; the announced words do not change.
	progress->received(2 * mb, 8 * mb);
	CHECK(progress->percent() == 25);
	CHECK(progress->status_text() == "Sending…");
	progress->received(6 * mb, 8 * mb);
	CHECK(progress->percent() == 75);
	CHECK(progress->status_text() == "Sending…");

	progress->finish();
	CHECK(progress->status_text() == "Sent.");
	CHECK(progress->percent() == -1);

	// Refused for its size: nothing of its own to say, the screen's refusal is.
	progress->start();
	progress->finish(false);
	CHECK(progress->status_text().empty());
}

TEST_CASE("without JavaScript there is no progress to show", "[upload_form][progress]")
{
	Wt::Test::WTestEnvironment environment;
	environment.setAjax(false);
	Wt::WApplication app{environment};

	auto* const progress = app.root()->addNew<ui::upload_progress>("upload");
	progress->start();
	CHECK(progress->status_text().empty());
	progress->finish();
	CHECK(progress->status_text().empty());
}

TEST_CASE("the browser's shrink is told the server's limits and the status to say Preparing… in",
          "[upload_form][progress]")
{
	// upload_shrink.js reads these instead of its own copies of the
	// constants, so the two cannot drift.
	Wt::Test::WTestEnvironment environment;
	Wt::WApplication           app{environment};

	auto* const group = app.root()->addNew<Wt::WContainerWidget>();
	group->setId("shrink-group");
	auto* const submit   = app.root()->addNew<Wt::WContainerWidget>();
	auto* const progress = app.root()->addNew<ui::upload_progress>("upload");
	ui::shrink_before_upload(group, submit, progress);

	CHECK(group->attributeValue("data-shrink-long-side").toUTF8() == std::to_string(media::shrink_long_side));
	CHECK(group->attributeValue("data-shrink-max-bytes").toUTF8() == std::to_string(media::max_received_bytes));
	CHECK(group->attributeValue("data-shrink-max-pixels").toUTF8() == std::to_string(media::max_pixels));
	CHECK(group->attributeValue("data-shrink-status").toUTF8() == "upload-progress-status");
}
