#include "widgets/upload_send.hpp"

#include <Wt/WApplication.h>
#include <Wt/WEnvironment.h>
#include <Wt/WLength.h>

#include <algorithm>
#include <string>

#include "build_version.hpp"
#include "media/image_shrink.hpp"
#include "widgets/ui_text.hpp"

namespace ui
{
	void shrink_before_upload(Wt::WContainerWidget* const file_group, Wt::WWidget* const submit,
	                          upload_progress* const progress)
	{
		file_group->setAttributeValue("data-shrink-long-side", std::to_string(media::shrink_long_side));
		file_group->setAttributeValue("data-shrink-max-bytes", std::to_string(media::max_received_bytes));
		file_group->setAttributeValue("data-shrink-max-pixels", std::to_string(media::max_pixels));
		if(progress != nullptr)
		{
			file_group->setAttributeValue("data-shrink-status", progress->status_id());
		}
		if(auto* const app = Wt::WApplication::instance())
		{
			app->require("/js/upload_shrink.js?v=" BUILD_VERSION);
		}
		file_group->doJavaScript("ntrUploadShrink.bind('" + file_group->id() + "','" + submit->id() + "');");
	}

	upload_progress::upload_progress(const std::string& id_prefix)
	{
		setId(id_prefix + "-progress");
		setStyleClass("upload-progress");

		m_status = addNew<Wt::WText>();
		m_status->setId(id_prefix + "-progress-status");
		m_status->setInline(false);
		m_status->setStyleClass("upload-progress-status");
		// A polite live region, not role="status": a screen's own status
		// (its success line) is the one role="status" on the page.
		m_status->setAttributeValue("aria-live", "polite");
		m_status->setAttributeValue("aria-atomic", "true");

		// The moving part, which a screen reader is not told about: the
		// status says when the send starts and ends.
		m_visual = addNew<Wt::WContainerWidget>();
		m_visual->setStyleClass("upload-progress-visual");
		m_visual->setAttributeValue("aria-hidden", "true");
		auto* const track = m_visual->addNew<Wt::WContainerWidget>();
		track->setId(id_prefix + "-progress-bar");
		track->setStyleClass("upload-progress-track");
		m_fill = track->addNew<Wt::WContainerWidget>();
		m_fill->setStyleClass("upload-progress-fill");
		m_number = m_visual->addNew<Wt::WText>();
		m_number->setId(id_prefix + "-progress-percent");
		m_number->setStyleClass("upload-progress-percent");
		m_visual->hide();
	}

	void upload_progress::follow(Wt::WFileUpload* const upload)
	{
		upload->dataReceived().connect([this](std::uint64_t current, std::uint64_t total) {
			received(current, total);
			// Outside an event of its own: the bar reaches the browser by the
			// server push upload() turned on.
			if(auto* const app = Wt::WApplication::instance())
			{
				app->triggerUpdate();
			}
		});
	}

	void upload_progress::start()
	{
		const auto* const app = Wt::WApplication::instance();
		if(app == nullptr || !app->environment().ajax())
		{
			return;
		}
		m_sending = true;
		m_percent = 0;
		set_plain_text(m_status, "Sending…");
		m_fill->setWidth(Wt::WLength{0, Wt::LengthUnit::Percentage});
		set_plain_text(m_number, "0%");
		m_visual->show();
	}

	void upload_progress::received(std::uint64_t current, std::uint64_t total)
	{
		if(!m_sending || total == 0)
		{
			return;
		}
		const auto percent = static_cast<int>(std::min<std::uint64_t>(current, total) * 100 / total);
		if(percent == m_percent)
		{
			return;
		}
		m_percent = percent;
		m_fill->setWidth(Wt::WLength{static_cast<double>(percent), Wt::LengthUnit::Percentage});
		set_plain_text(m_number, std::to_string(percent) + "%");
	}

	void upload_progress::finish(bool arrived)
	{
		m_visual->hide();
		m_percent = -1;
		if(!m_sending)
		{
			return;
		}
		m_sending = false;
		set_plain_text(m_status, arrived ? "Sent." : "");
	}

	std::string upload_progress::status_text() const
	{
		return m_status->text().toUTF8();
	}
} // namespace ui
