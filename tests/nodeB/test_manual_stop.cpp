// Host test for AgroSmart_NodeB/manual_stop.cpp
#include <stdint.h>
#include "mini_test.h"
#include "manual_stop.h"

static const uint32_t HOLD = 2UL * 60UL * 60UL * 1000UL;     // 2 h

TEST(inactive_by_default_and_after_release)
{
    manualStopRelease();
    CHECK(!manualStopActive(1000));
    manualStopEngage(1000, HOLD);
    CHECK(manualStopActive(1001));
    manualStopRelease();
    CHECK(!manualStopActive(1002));
}

TEST(latch_holds_for_the_full_period_then_expires)
{
    manualStopRelease();
    manualStopEngage(10000, HOLD);
    CHECK(manualStopActive(10000));
    CHECK(manualStopActive(10000 + HOLD - 1));
    CHECK(!manualStopActive(10000 + HOLD));          // expired exactly at the hold time
    CHECK(!manualStopActive(10000 + HOLD + 5000));   // stays released
}

TEST(engaging_again_extends_the_hold)
{
    manualStopRelease();
    manualStopEngage(0, 1000);
    manualStopEngage(900, 1000);                     // second press just before expiry
    CHECK(manualStopActive(1500));                   // original would have expired at 1000
    CHECK(!manualStopActive(1900));
}

TEST(millis_wraparound_is_safe)
{
    manualStopRelease();
    uint32_t now = 0xFFFFFF00u;                      // millis() about to wrap (~49.7 days)
    manualStopEngage(now, 1000);                     // expires after the wrap
    CHECK(manualStopActive(now + 500));
    CHECK(!manualStopActive(now + 1000));
}

TEST(until_value_zero_is_never_used_as_engaged_marker)
{
    manualStopRelease();
    manualStopEngage(0xFFFFFFFFu - 99, 100);         // now + hold == 0 after wrap
    CHECK(manualStopActive(0xFFFFFFFFu - 50));
}

int main()
{
    RUN(inactive_by_default_and_after_release);
    RUN(latch_holds_for_the_full_period_then_expires);
    RUN(engaging_again_extends_the_hold);
    RUN(millis_wraparound_is_safe);
    RUN(until_value_zero_is_never_used_as_engaged_marker);
    return TEST_SUMMARY();
}
