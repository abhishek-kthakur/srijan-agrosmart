// Host test for AgroSmart_NodeB/ack_tracker.cpp
#include <stdint.h>
#include <string.h>
#include "mini_test.h"
#include "ack_tracker.h"

static const uint32_t TIMEOUT = 5000;
static const uint8_t RETRIES  = 3;

static NodeCCommand make_cmd(const char *id)
{
    NodeCCommand c;
    memset(&c, 0, sizeof(c));
    strncpy(c.command_id, id, sizeof(c.command_id) - 1);
    c.target_volume_l = 40.0f;
    c.max_runtime_sec = 600;
    c.zone_id         = 1;
    return c;
}

TEST(idle_tracker_does_nothing)
{
    AckTracker t;
    tracker_init(&t);
    CHECK(!tracker_active(&t));
    CHECK(tracker_tick(&t, 123456, TIMEOUT, RETRIES) == TRACKER_WAIT);
    CHECK(tracker_on_ack(&t, 1, ACK_STATUS_ACCEPTED) == TRACKER_ACK_NO_MATCH);
}

TEST(ack_before_deadline_stops_everything)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 7, 1000, TIMEOUT);
    CHECK(tracker_active(&t));
    CHECK(tracker_tick(&t, 3000, TIMEOUT, RETRIES) == TRACKER_WAIT);
    CHECK(tracker_on_ack(&t, 7, ACK_STATUS_ACCEPTED) == TRACKER_ACK_ACCEPTED);
    CHECK(!tracker_active(&t));
    CHECK(tracker_tick(&t, 99999, TIMEOUT, RETRIES) == TRACKER_WAIT);
}

TEST(silence_means_retries_then_give_up)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 9, 0, TIMEOUT);
    int retries     = 0;
    TrackerAction a = TRACKER_WAIT;
    for (uint32_t now = 0; now <= 100000 && a != TRACKER_GIVE_UP; now += 100) {
        a = tracker_tick(&t, now, TIMEOUT, RETRIES);
        if (a == TRACKER_RETRY) retries++;
    }
    CHECK_EQ(retries, RETRIES);  // 1 original + 3 re-sends in total
    CHECK(a == TRACKER_GIVE_UP);
    CHECK(!tracker_active(&t));
}

TEST(retries_are_spaced_by_the_timeout)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 1, 10000, TIMEOUT);
    CHECK(tracker_tick(&t, 14999, TIMEOUT, RETRIES) == TRACKER_WAIT);
    CHECK(tracker_tick(&t, 15000, TIMEOUT, RETRIES) == TRACKER_RETRY);
    CHECK(tracker_tick(&t, 15001, TIMEOUT, RETRIES) == TRACKER_WAIT);  // new deadline armed
    CHECK(tracker_tick(&t, 19999, TIMEOUT, RETRIES) == TRACKER_WAIT);
    CHECK(tracker_tick(&t, 20000, TIMEOUT, RETRIES) == TRACKER_RETRY);
}

TEST(ack_after_a_retry_still_counts)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 4, 0, TIMEOUT);
    CHECK(tracker_tick(&t, 5000, TIMEOUT, RETRIES) == TRACKER_RETRY);
    CHECK(tracker_on_ack(&t, 4, ACK_STATUS_DUPLICATE) == TRACKER_ACK_ACCEPTED);  // original ACK was lost
    CHECK(!tracker_active(&t));
}

TEST(ack_for_another_sequence_is_ignored)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 4, 0, TIMEOUT);
    CHECK(tracker_on_ack(&t, 3, ACK_STATUS_ACCEPTED) == TRACKER_ACK_NO_MATCH);
    CHECK(tracker_on_ack(&t, 5, ACK_STATUS_ACCEPTED) == TRACKER_ACK_NO_MATCH);
    CHECK(tracker_active(&t));
}

TEST(a_stale_token_rejection_is_reported_as_stale_and_ends_the_retrying)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_S"), 8, 0, TIMEOUT);
    CHECK(tracker_on_ack(&t, 8, ACK_STATUS_REJECTED_STALE) == TRACKER_ACK_REJECTED_STALE);
    CHECK(!tracker_active(&t));
}

TEST(an_unknown_ack_status_is_never_taken_for_success)
{
    // A status this firmware does not know (a newer Node C, or a corrupted byte that still passed the
    // checksum) must not start a pump-cycle accounting as if the command had been accepted.
    for (int status = 0x05; status <= 0xFF; status += 7) {
        AckTracker t;
        tracker_init(&t);
        tracker_start(&t, make_cmd("CMD_U"), 3, 0, TIMEOUT);
        CHECK(tracker_on_ack(&t, 3, (uint8_t)status) == TRACKER_ACK_REJECTED_INVALID);
    }
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_OK"), 4, 0, TIMEOUT);
    CHECK(tracker_on_ack(&t, 4, ACK_STATUS_ACCEPTED) == TRACKER_ACK_ACCEPTED);  // the known good ones still work
    tracker_start(&t, make_cmd("CMD_DUP"), 5, 0, TIMEOUT);
    CHECK(tracker_on_ack(&t, 5, ACK_STATUS_DUPLICATE) == TRACKER_ACK_ACCEPTED);
}

TEST(rejections_end_the_retrying_and_are_reported)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 2, 0, TIMEOUT);
    CHECK(tracker_on_ack(&t, 2, ACK_STATUS_REJECTED_BUSY) == TRACKER_ACK_REJECTED_BUSY);
    CHECK(!tracker_active(&t));
    tracker_start(&t, make_cmd("CMD_B"), 3, 0, TIMEOUT);
    CHECK(tracker_on_ack(&t, 3, ACK_STATUS_REJECTED_INVALID) == TRACKER_ACK_REJECTED_INVALID);
    CHECK(!tracker_active(&t));
}

TEST(a_late_second_ack_is_not_matched)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 6, 0, TIMEOUT);
    CHECK(tracker_on_ack(&t, 6, ACK_STATUS_ACCEPTED) == TRACKER_ACK_ACCEPTED);
    CHECK(tracker_on_ack(&t, 6, ACK_STATUS_DUPLICATE) == TRACKER_ACK_NO_MATCH);
}

TEST(command_copy_is_kept_for_the_resend)
{
    AckTracker t;
    tracker_init(&t);
    NodeCCommand c = make_cmd("CMD_KEEP");
    tracker_start(&t, c, 11, 0, TIMEOUT);
    c.target_volume_l = 1.0f;  // caller's copy changes afterwards
    CHECK(strcmp(t.cmd.command_id, "CMD_KEEP") == 0);
    CHECK_NEAR(t.cmd.target_volume_l, 40.0, 1e-3);
    CHECK_EQ(t.seq, 11);
}

TEST(millis_wraparound_is_safe)
{
    AckTracker t;
    tracker_init(&t);
    uint32_t start = 0xFFFFFC00u;  // deadline lands after the wrap
    tracker_start(&t, make_cmd("CMD_A"), 1, start, TIMEOUT);
    CHECK(tracker_tick(&t, start + 4999, TIMEOUT, RETRIES) == TRACKER_WAIT);
    CHECK(tracker_tick(&t, start + 5000, TIMEOUT, RETRIES) == TRACKER_RETRY);
}

TEST(zero_retries_gives_up_after_one_timeout)
{
    AckTracker t;
    tracker_init(&t);
    tracker_start(&t, make_cmd("CMD_A"), 1, 0, TIMEOUT);
    CHECK(tracker_tick(&t, 5000, TIMEOUT, 0) == TRACKER_GIVE_UP);
}

int main()
{
    RUN(idle_tracker_does_nothing);
    RUN(ack_before_deadline_stops_everything);
    RUN(silence_means_retries_then_give_up);
    RUN(retries_are_spaced_by_the_timeout);
    RUN(ack_after_a_retry_still_counts);
    RUN(ack_for_another_sequence_is_ignored);
    RUN(a_stale_token_rejection_is_reported_as_stale_and_ends_the_retrying);
    RUN(an_unknown_ack_status_is_never_taken_for_success);
    RUN(rejections_end_the_retrying_and_are_reported);
    RUN(a_late_second_ack_is_not_matched);
    RUN(command_copy_is_kept_for_the_resend);
    RUN(millis_wraparound_is_safe);
    RUN(zero_retries_gives_up_after_one_timeout);
    return TEST_SUMMARY();
}
