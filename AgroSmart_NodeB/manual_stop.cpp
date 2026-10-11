#include "manual_stop.h"

// 0 = not engaged, otherwise the millis() value at which the hold expires.
static volatile uint32_t s_until_ms = 0;

void manualStopEngage(uint32_t now_ms, uint32_t hold_ms)
{
    uint32_t until = now_ms + hold_ms;
    s_until_ms = (until == 0) ? 1 : until;       // 0 is reserved for "not engaged"
}

void manualStopRelease()
{
    s_until_ms = 0;
}

bool manualStopActive(uint32_t now_ms)
{
    uint32_t until = s_until_ms;
    if (until == 0) return false;
    if ((int32_t)(now_ms - until) >= 0) {
        // Expired. Clear only if nobody re-engaged in the meantime.
        __sync_bool_compare_and_swap(&s_until_ms, until, 0u);
        return false;
    }
    return true;
}
