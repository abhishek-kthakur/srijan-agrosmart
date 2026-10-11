// Host test for AgroSmart_NodeA/soil_stale.cpp
#include <math.h>
#include "mini_test.h"
#include "soil_stale.h"

static const float R1[SOIL_VALUE_COUNT] = {22.5f, 24.1f, 1.2f, 6.8f, 45, 30, 180};

TEST(first_reading_is_never_stale)
{
    SoilStaleState s; soilStaleInit(&s);
    CHECK(!soilStaleUpdate(&s, R1, 3));
}

TEST(stale_after_threshold_identical_repeats)
{
    SoilStaleState s; soilStaleInit(&s);
    soilStaleUpdate(&s, R1, 3);                 // baseline
    CHECK(!soilStaleUpdate(&s, R1, 3));         // repeat 1
    CHECK(!soilStaleUpdate(&s, R1, 3));         // repeat 2
    CHECK(soilStaleUpdate(&s, R1, 3));          // repeat 3 -> stale
    CHECK(soilStaleUpdate(&s, R1, 3));          // stays stale while stuck
}

TEST(any_change_resets_the_counter)
{
    SoilStaleState s; soilStaleInit(&s);
    float v[SOIL_VALUE_COUNT]; for (int i = 0; i < SOIL_VALUE_COUNT; i++) v[i] = R1[i];
    soilStaleUpdate(&s, v, 3); soilStaleUpdate(&s, v, 3); soilStaleUpdate(&s, v, 3);
    v[0] += 0.1f;                                // moisture moved by one count
    CHECK(!soilStaleUpdate(&s, v, 3));
    CHECK(s.identicalCount == 0);
    soilStaleUpdate(&s, v, 3); soilStaleUpdate(&s, v, 3);
    CHECK(soilStaleUpdate(&s, v, 3));            // needs a fresh run of 3 repeats
}

TEST(a_change_in_a_single_channel_is_enough)
{
    SoilStaleState s; soilStaleInit(&s);
    float v[SOIL_VALUE_COUNT]; for (int i = 0; i < SOIL_VALUE_COUNT; i++) v[i] = R1[i];
    for (int n = 0; n < 50; n++) {
        v[6] = (n % 2) ? 180 : 181;              // only potassium flickers
        CHECK(!soilStaleUpdate(&s, v, 3));
    }
}

TEST(nan_resets_and_is_not_stale)
{
    SoilStaleState s; soilStaleInit(&s);
    soilStaleUpdate(&s, R1, 2); soilStaleUpdate(&s, R1, 2);
    float bad[SOIL_VALUE_COUNT]; for (int i = 0; i < SOIL_VALUE_COUNT; i++) bad[i] = NAN;
    CHECK(!soilStaleUpdate(&s, bad, 2));
    CHECK(!s.haveLast);
    CHECK(!soilStaleUpdate(&s, R1, 2));          // starts over
    CHECK(s.identicalCount == 0);
}

TEST(production_threshold_30_means_31_identical_readings)
{
    SoilStaleState s; soilStaleInit(&s);
    int firstStale = -1;
    for (int n = 1; n <= 40; n++) {
        if (soilStaleUpdate(&s, R1, 30) && firstStale < 0) firstStale = n;
    }
    CHECK_EQ(firstStale, 31);
}

int main()
{
    RUN(first_reading_is_never_stale);
    RUN(stale_after_threshold_identical_repeats);
    RUN(any_change_resets_the_counter);
    RUN(a_change_in_a_single_channel_is_enough);
    RUN(nan_resets_and_is_not_stale);
    RUN(production_threshold_30_means_31_identical_readings);
    return TEST_SUMMARY();
}
