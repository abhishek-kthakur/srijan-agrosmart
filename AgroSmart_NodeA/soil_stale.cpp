#include <math.h>
#include <string.h>
#include "soil_stale.h"

void soilStaleInit(SoilStaleState *s)
{
    memset(s, 0, sizeof(*s));
}

bool soilStaleUpdate(SoilStaleState *s, const float values[SOIL_VALUE_COUNT],
                     uint16_t threshold)
{
    for (int i = 0; i < SOIL_VALUE_COUNT; i++) {
        if (isnan(values[i])) {          // failed read: not evidence of a stuck probe
            s->haveLast = false;
            s->identicalCount = 0;
            return false;
        }
    }

    if (!s->haveLast) {
        memcpy(s->last, values, sizeof(s->last));
        s->haveLast = true;
        s->identicalCount = 0;
        return false;
    }

    // Register values are integers scaled by a constant, so identical raw
    // readings give bit-identical floats: exact comparison is intentional.
    bool same = (memcmp(s->last, values, sizeof(s->last)) == 0);
    if (same) {
        if (s->identicalCount < 0xFFFF) s->identicalCount++;
    } else {
        memcpy(s->last, values, sizeof(s->last));
        s->identicalCount = 0;
    }

    return same && (s->identicalCount >= threshold);
}
