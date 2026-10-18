// Host test for AgroSmart_NodeA/gps_core.cpp (the real firmware source, compiled
// against the fake Arduino layer in tests/stubs).
#include <Arduino.h>
#include <string>
#include "mini_test.h"
#include "gps_core.h"
#include "enums.h"

uint32_t g_millis = 0;
FakeSerial Serial;
FakeSerial Serial1;

// Build "$<body>*<checksum>\r\n"
static std::string nmea(const char *body)
{
    unsigned cs = 0;
    for (const char *p = body; *p; p++) cs ^= (unsigned char)*p;
    char tail[8];
    snprintf(tail, sizeof(tail), "*%02X\r\n", cs);
    return std::string("$") + body + tail;
}

// 2026-10-10 09:27:50 UTC -> 1791624470 (checked independently with Python)
static const char *RMC_GOOD = "GNRMC,092750.00,A,2800.0000,N,07700.0000,E,0.5,54.7,101026,,,A";
static const char *GGA_GOOD = "GPGGA,092750.00,2800.0000,N,07700.0000,E,1,08,0.9,230.0,M,-40.0,M,,";

static MasterSensorRecord blank()
{
    MasterSensorRecord r;
    memset(&r, 0, sizeof(r));
    return r;
}

// Each test starts "10 hours later" than the previous one so that any fix/time
// left in gps_core's file-static state has expired. Time only moves forward,
// exactly like the real millis().
static uint32_t start()
{
    g_millis += 10UL * 3600UL * 1000UL;
    Serial1.clear();
    return g_millis;
}

TEST(valid_rmc_gives_position_time_and_no_fault)
{
    uint32_t t0 __attribute__((unused)) = start();
    Serial1.feed(nmea(GGA_GOOD).c_str());
    Serial1.feed(nmea(RMC_GOOD).c_str());
    gpsPoll();

    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK(r.gps_valid == 1);
    CHECK_NEAR(r.latitude, 28.0, 1e-4);
    CHECK_NEAR(r.longitude, 77.0, 1e-4);
    CHECK(r.timestamp_valid == 1);
    CHECK_EQ(r.timestamp_epoch, 1791624470LL);
    CHECK((r.health_flag & HEALTH_NODEA_GPS_FAULT) == 0);

    GpsStatus g = gpsGetStatus();
    CHECK(g.fixValid);
    CHECK_EQ(g.satellites, 8);
    CHECK_NEAR(g.hdop, 0.9, 1e-3);
}

TEST(southern_western_hemispheres_are_negative)
{
    uint32_t t0 __attribute__((unused)) = start();
    Serial1.feed(nmea("GPRMC,010203,A,3354.0000,S,01824.0000,E,0,0,150726,,,A").c_str());
    gpsPoll();
    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK_NEAR(r.latitude, -33.9, 1e-4);
    Serial1.feed(nmea("GPRMC,010204,A,4042.0000,N,07400.0000,W,0,0,150726,,,A").c_str());
    gpsPoll();
    r = blank();
    gpsApply(r);
    CHECK_NEAR(r.longitude, -74.0, 1e-4);
}

TEST(bad_checksum_is_rejected)
{
    uint32_t t0 __attribute__((unused)) = start();
    std::string s                       = nmea(RMC_GOOD);
    s[s.size() - 4]                     = (s[s.size() - 4] == '0') ? '1' : '0';  // corrupt a checksum digit
    GpsStatus before                    = gpsGetStatus();
    Serial1.feed(s.c_str());
    gpsPoll();
    GpsStatus after = gpsGetStatus();
    CHECK_EQ(after.sentencesBad, before.sentencesBad + 1);
    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK(r.gps_valid == 0);
}

TEST(status_V_means_no_fix)
{
    uint32_t t0 __attribute__((unused)) = start();
    Serial1.feed(nmea("GNRMC,092750.00,V,,,,,,,101026,,,N").c_str());
    gpsPoll();
    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK(r.gps_valid == 0);
    CHECK((r.health_flag & HEALTH_NODEA_GPS_FAULT) != 0);
}

TEST(fix_goes_stale_but_last_position_is_kept)
{
    uint32_t t0 __attribute__((unused)) = start();
    Serial1.feed(nmea(RMC_GOOD).c_str());
    gpsPoll();
    g_millis             = t0 + 6000;  // 6 s > GPS_FIX_MAX_AGE_MS (5 s)
    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK(r.gps_valid == 0);
    CHECK((r.health_flag & HEALTH_NODEA_GPS_FAULT) != 0);
    CHECK_NEAR(r.latitude, 28.0, 1e-4);  // last known position still reported
    CHECK(r.timestamp_valid == 1);       // time keeps free-running on millis()
}

TEST(time_free_runs_then_expires)
{
    uint32_t t0 __attribute__((unused)) = start();
    Serial1.feed(nmea(RMC_GOOD).c_str());
    gpsPoll();

    g_millis             = t0 + 120000UL;  // +120 s
    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK_EQ(r.timestamp_epoch, 1791624470LL + 120);

    g_millis = t0 + 3600000UL + 1;  // beyond GPS_TIME_MAX_AGE_MS
    r        = blank();
    gpsApply(r);
    CHECK(r.timestamp_valid == 0);
}

TEST(sentence_split_across_polls_is_reassembled)
{
    uint32_t t0 __attribute__((unused)) = start();
    std::string s                       = nmea(RMC_GOOD);
    Serial1.feed(s.substr(0, 20).c_str());
    gpsPoll();
    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK(r.gps_valid == 0);
    Serial1.feed(s.substr(20).c_str());
    gpsPoll();
    r = blank();
    gpsApply(r);
    CHECK(r.gps_valid == 1);
}

TEST(garbage_and_overlong_lines_do_not_crash_or_fix)
{
    uint32_t t0 __attribute__((unused)) = start();
    std::string junk(500, 'X');
    Serial1.feed(("$" + junk + "\r\n").c_str());
    Serial1.feed("\xff\xfe\x00garbage$$$$,,,*ZZ\r\n");
    gpsPoll();
    MasterSensorRecord r = blank();
    gpsApply(r);
    CHECK(r.gps_valid == 0);
}

TEST(implausible_dates_are_not_trusted_as_time)
{
    // 1) GPS-epoch default 06-01-1980 reads as 2080 with a 2-digit year.
    // 2) Old-firmware week-rollover bug reports a date ~19.7 years early (2006).
    // 3) A receiver reporting 1970-style garbage (year 70 -> 2070).
    // In every case the position is still good; only the time must be refused.
    const char *dates[] = {"060180", "150806", "010170"};
    for (unsigned i = 0; i < sizeof(dates) / sizeof(dates[0]); i++) {
        start();
        std::string body = std::string("GNRMC,000000.00,A,2800.0000,N,07700.0000,E,0,0,") + dates[i] + ",,,A";
        Serial1.feed(nmea(body.c_str()).c_str());
        gpsPoll();
        MasterSensorRecord r = blank();
        gpsApply(r);
        CHECK(r.gps_valid == 1);
        CHECK(r.timestamp_valid == 0);
        CHECK(r.timestamp_epoch == 0);
    }
}

TEST(plausible_dates_at_both_edges_are_accepted)
{
    const char *dates[] = {"010124", "311260"};  // 2024-01-01 and 2060-12-31
    for (unsigned i = 0; i < sizeof(dates) / sizeof(dates[0]); i++) {
        start();
        std::string body = std::string("GNRMC,120000.00,A,2800.0000,N,07700.0000,E,0,0,") + dates[i] + ",,,A";
        Serial1.feed(nmea(body.c_str()).c_str());
        gpsPoll();
        MasterSensorRecord r = blank();
        gpsApply(r);
        CHECK(r.timestamp_valid == 1);
    }
}

TEST(received_byte_counter_tracks_uart_traffic)
{
    // The "NO DATA from module" wiring diagnostic relies on charsSeen staying 0
    // when nothing arrives, and increasing when anything does.
    start();
    GpsStatus before = gpsGetStatus();
    CHECK(!before.fixValid);
    Serial1.feed("12345");
    gpsPoll();
    GpsStatus after = gpsGetStatus();
    CHECK_EQ(after.charsSeen, before.charsSeen + 5);
    gpsPoll();  // nothing new
    CHECK_EQ(gpsGetStatus().charsSeen, after.charsSeen);
}

int main()
{
    RUN(valid_rmc_gives_position_time_and_no_fault);
    RUN(southern_western_hemispheres_are_negative);
    RUN(bad_checksum_is_rejected);
    RUN(status_V_means_no_fix);
    RUN(fix_goes_stale_but_last_position_is_kept);
    RUN(time_free_runs_then_expires);
    RUN(sentence_split_across_polls_is_reassembled);
    RUN(garbage_and_overlong_lines_do_not_crash_or_fix);
    RUN(implausible_dates_are_not_trusted_as_time);
    RUN(plausible_dates_at_both_edges_are_accepted);
    RUN(received_byte_counter_tracks_uart_traffic);
    return TEST_SUMMARY();
}
