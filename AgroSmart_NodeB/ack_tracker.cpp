#include <string.h>
#include "ack_tracker.h"
#include "lora_protocol.h"          // ACK_STATUS_* codes

// Wrap-safe "now has reached target" for millis() counters.
static bool reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

void tracker_init(AckTracker *t)
{
    memset(t, 0, sizeof(*t));
}

bool tracker_active(const AckTracker *t)
{
    return t->active != 0;
}

void tracker_start(AckTracker *t, const NodeCCommand &cmd, uint16_t seq,
                   uint32_t now_ms, uint32_t timeout_ms)
{
    t->active      = 1;
    t->attempts    = 1;
    t->seq         = seq;
    t->deadline_ms = now_ms + timeout_ms;
    t->cmd         = cmd;
}

TrackerAck tracker_on_ack(AckTracker *t, uint16_t acked_seq, uint8_t status)
{
    if (!t->active || acked_seq != t->seq) return TRACKER_ACK_NO_MATCH;

    t->active = 0;
    switch (status) {
        case ACK_STATUS_ACCEPTED:
        case ACK_STATUS_DUPLICATE:        return TRACKER_ACK_ACCEPTED;
        case ACK_STATUS_REJECTED_BUSY:    return TRACKER_ACK_REJECTED_BUSY;
        case ACK_STATUS_REJECTED_STALE:   return TRACKER_ACK_REJECTED_STALE;
        case ACK_STATUS_REJECTED_INVALID:
        default:                          return TRACKER_ACK_REJECTED_INVALID;   // unknown status: never "success"
    }
}

TrackerAction tracker_tick(AckTracker *t, uint32_t now_ms, uint32_t timeout_ms,
                           uint8_t max_retries)
{
    if (!t->active || !reached(now_ms, t->deadline_ms)) return TRACKER_WAIT;

    if (t->attempts > max_retries) {          // original + max_retries re-sends all unanswered
        t->active = 0;
        return TRACKER_GIVE_UP;
    }
    t->attempts++;
    t->deadline_ms = now_ms + timeout_ms;
    return TRACKER_RETRY;
}
