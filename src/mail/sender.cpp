#include "mail/sender.hpp"

#include <utility>

namespace mail
{
	sender::sender(queue& q, transport& t, int max_attempts, std::function<bool()> should_stop):
	  m_queue{q},
	  m_transport{t},
	  m_max_attempts{max_attempts},
	  m_should_stop{std::move(should_stop)}
	{
	}

	sender::drain_report sender::drain_once(int batch)
	{
		drain_report report;

		for(const auto& queued: m_queue.pending(batch))
		{
			// Checked before every send, not after: a dead SMTP host can
			// block for the SYN timeout on the connect itself, so the check
			// has to run before that call is even made.
			if(m_should_stop && m_should_stop())
			{
				break;
			}

			const auto result = m_transport.send(queued.msg);

			if(result.ok)
			{
				m_queue.mark_sent(queued.id);
				++report.sent;
				continue;
			}

			// attempts is what the row recorded BEFORE this attempt, so the
			// one just made is attempts + 1. Comparing the pre-attempt value
			// would give one retry more than max_attempts asks for.
			const bool out_of_attempts = (queued.attempts + 1) >= m_max_attempts;
			if(result.permanent || out_of_attempts)
			{
				m_queue.mark_permanently_failed(queued.id, result.error);
				++report.abandoned;
				continue;
			}

			m_queue.mark_attempt_failed(queued.id, result.error);
			++report.retried;
		}

		return report;
	}
} // namespace mail
