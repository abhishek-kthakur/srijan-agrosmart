#pragma once

#include <stdint.h>
#include "structs.h"
#include "lora_protocol.h"          // ACK_STATUS_* codes used with tracker_on_ack()

// ═══════════════════════════════════════════════════════════════════════════
// ack_tracker - "send, wait for the ACK, retry" bookkeeping for ONE command.
//
// Pure logic (no radio, no FreeRTOS) so it is unit-tested on a PC. lora_task owns
// one instance; it does the transmitting, this decides WHEN.
//
//   * A command is transmitted once, then re-sent (same sequence id, so Node C
//     can recognise a repeat) every `timeout_ms` until an ACK arrives or
//     `max_retries` re-sends have all gone unanswered.
//   * Waiting never blocks: lora_task keeps receiving while a command is pending.
//   * An ACK counts only if its acknowledged sequence matches the pending command.
//   * Any ACK ends the retrying, including REJECTED_*: Node C heard us, it just
//     said no. (Node C then closes the cycle with an IRRIGATION_FAILED feedback.)
// ═══════════════════════════════════════════════════════════════════════════

struct AckTracker {
    uint8_t      active;
    uint8_t      attempts;        // transmissions made so far (1 = original only)
    uint16_t     seq;
    uint32_t     deadline_ms;     // when to give up waiting for THIS attempt
    NodeCCommand cmd;
};

enum TrackerAck {
    TRACKER_ACK_NO_MATCH = 0,     // nothing pending, or a different sequence
    TRACKER_ACK_ACCEPTED,         // Node C started it (or had already done so)
    TRACKER_ACK_REJECTED_BUSY,
    TRACKER_ACK_REJECTED_INVALID,
    TRACKER_ACK_REJECTED_STALE    // freshness token not Node C's current or previous one
};

enum TrackerAction {
    TRACKER_WAIT = 0,             // nothing to do now
    TRACKER_RETRY,                // re-transmit the pending command now
    TRACKER_GIVE_UP               // retries exhausted; tracker is now idle
};

void          tracker_init(AckTracker *t);
bool          tracker_active(const AckTracker *t);

// Begin tracking a command that has just been transmitted for the first time.
void          tracker_start(AckTracker *t, const NodeCCommand &cmd, uint16_t seq,
                            uint32_t now_ms, uint32_t timeout_ms);

TrackerAck    tracker_on_ack(AckTracker *t, uint16_t acked_seq, uint8_t status);

// Call regularly. On TRACKER_RETRY the caller re-sends t->cmd with t->seq and
// FLAG_IS_RETRY; the next deadline is already armed.
TrackerAction tracker_tick(AckTracker *t, uint32_t now_ms, uint32_t timeout_ms,
                           uint8_t max_retries);
