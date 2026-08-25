#pragma once

#include <functional>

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
		//
		// should_stop is checked at the top of every loop iteration, before
		// the next message is attempted. Wt::Mail::Client has no connect
		// timeout, so a firewalled-off SMTP host blocks each connect for the
		// kernel's SYN timeout (roughly two minutes) — with up to 25 messages
		// in a batch and no way to bail out mid-drain, shutdown could take
		// far longer than any deployment's grace period. Empty by default:
		// most callers (tests, in particular) have no reason to stop early.
		sender(queue& q, transport& t, int max_attempts = 5, std::function<bool()> should_stop = {});

		drain_report drain_once(int batch = 25);

	private:
		queue&                m_queue;
		transport&            m_transport;
		int                   m_max_attempts;
		std::function<bool()> m_should_stop;
	};
} // namespace mail
