#pragma once

#include "mail/mail_queue.hpp"
#include "mail/transport.hpp"

namespace mail
{
	// Drains the outbox against a transport.
	//
	// drain_once() is the whole of the behaviour and is called directly by
	// tests: a background thread that owned the loop would make retry and
	// abandonment reachable only by waiting on a clock. Task 7 wires a thread
	// that calls this on an interval; nothing about the policy lives there.
	class sender
	{
	public:
		struct drain_report
		{
			int sent{0};
			int retried{0};
			int abandoned{0};
		};

		// max_attempts caps temporary failures. A queue that never gives up is
		// a queue that never drains: one unreachable address would hold up
		// every message behind it forever.
		sender(queue& q, transport& t, int max_attempts = 5);

		drain_report drain_once(int batch = 25);

	private:
		queue&     m_queue;
		transport& m_transport;
		int        m_max_attempts;
	};
} // namespace mail
