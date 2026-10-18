#include <Arduino.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gps_core.h"
#include "pins.h"
#include "config.h"
#include "enums.h"

// ═══════════════════════════════════════════════════════════════════════════
// Minimal NMEA-0183 parser (RMC + GGA) for the NEO-6M / NEO-M8N.
// Self-contained on purpose: no external GPS library dependency.
//
// Never blocks. gpsPoll() only consumes bytes already sitting in the UART
// buffer, so a missing/unplugged module costs nothing in the sensor cycle.
// ═══════════════════════════════════════════════════════════════════════════

static const uint8_t NMEA_MAX_FIELDS = 16;
static const uint8_t NMEA_LINE_MAX   = 100;  // NMEA max is 82 chars

static char s_line[NMEA_LINE_MAX];
static uint8_t s_len = 0;
static bool s_inLine = false;

// ── Last known good state ───────────────────────────────────────────────
static bool s_havePos   = false;
static double s_lat     = 0.0;
static double s_lon     = 0.0;
static uint32_t s_posMs = 0;

static bool s_haveTime       = false;
static uint32_t s_epochAtFix = 0;
static uint32_t s_timeMs     = 0;

static uint8_t s_sats = 0;
static float s_hdop   = 99.9f;

static uint32_t s_chars = 0;
static uint32_t s_ok    = 0;
static uint32_t s_bad   = 0;

// ── Helpers ─────────────────────────────────────────────────────────────

static int hexVal(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// ddmm.mmmm (lat) / dddmm.mmmm (lon) -> signed decimal degrees
static bool parseCoord(const char *s, const char *hemi, double &out)
{
    if (!s || !*s || !hemi || !*hemi) return false;
    double v   = atof(s);
    double deg = floor(v / 100.0);
    double min = v - deg * 100.0;
    if (min < 0.0 || min >= 60.0) return false;
    double dec = deg + min / 60.0;
    if (hemi[0] == 'S' || hemi[0] == 'W') dec = -dec;
    out = dec;
    return true;
}

// Days since 1970-01-01 for a proleptic Gregorian date (Hinnant's algorithm)
static int32_t daysFromCivil(int y, unsigned m, unsigned d)
{
    y -= (m <= 2);
    const int era      = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int32_t)doe - 719468;
}

// hhmmss(.ss) + ddmmyy -> unix epoch; false if implausible
static bool parseEpoch(const char *hhmmss, const char *ddmmyy, uint32_t &out)
{
    if (!hhmmss || strlen(hhmmss) < 6 || !ddmmyy || strlen(ddmmyy) < 6) return false;
    for (int i = 0; i < 6; i++) {
        if (hhmmss[i] < '0' || hhmmss[i] > '9') return false;
        if (ddmmyy[i] < '0' || ddmmyy[i] > '9') return false;
    }
    int hh = (hhmmss[0] - '0') * 10 + (hhmmss[1] - '0');
    int mm = (hhmmss[2] - '0') * 10 + (hhmmss[3] - '0');
    int ss = (hhmmss[4] - '0') * 10 + (hhmmss[5] - '0');
    int dd = (ddmmyy[0] - '0') * 10 + (ddmmyy[1] - '0');
    int mo = (ddmmyy[2] - '0') * 10 + (ddmmyy[3] - '0');
    int yy = (ddmmyy[4] - '0') * 10 + (ddmmyy[5] - '0');
    int yr = 2000 + yy;

    if (hh > 23 || mm > 59 || ss > 60 || dd < 1 || dd > 31 || mo < 1 || mo > 12) return false;
    // Plausibility window. NMEA carries a 2-digit year, so the receiver's default
    // date 06-01-1980 would read as 2080, and modules with old firmware report
    // dates ~19.7 years early after the GPS week-number rollover (e.g. 2006).
    // Both fall outside 2024..2060 and are rejected.
    if (yr < 2024 || yr > 2060) return false;

    int32_t days = daysFromCivil(yr, (unsigned)mo, (unsigned)dd);
    out          = (uint32_t)days * 86400UL + (uint32_t)hh * 3600UL + (uint32_t)mm * 60UL + (uint32_t)ss;
    return true;
}

// ── Sentence handlers ───────────────────────────────────────────────────

static void handleRMC(char *f[], uint8_t n)
{
    // $xxRMC,time,status,lat,N/S,lon,E/W,speed,course,date,...
    if (n < 10) return;
    if (f[2][0] != 'A') return;  // 'V' = no fix

    double lat, lon;
    if (!parseCoord(f[3], f[4], lat) || !parseCoord(f[5], f[6], lon)) return;
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) return;

    s_lat     = lat;
    s_lon     = lon;
    s_posMs   = millis();
    s_havePos = true;

    uint32_t epoch;
    if (parseEpoch(f[1], f[9], epoch)) {
        s_epochAtFix = epoch;
        s_timeMs     = millis();
        s_haveTime   = true;
    }
}

static void handleGGA(char *f[], uint8_t n)
{
    // $xxGGA,time,lat,N/S,lon,E/W,quality,sats,hdop,...
    if (n < 9) return;
    int quality = atoi(f[6]);
    if (quality > 0) {
        s_sats = (uint8_t)atoi(f[7]);
        if (f[8][0]) s_hdop = (float)atof(f[8]);
    } else {
        s_sats = (uint8_t)atoi(f[7]);
    }
}

static void processLine(char *line, uint8_t len)
{
    if (len < 9 || line[0] != '$') return;

    char *star = (char *)memchr(line, '*', len);
    if (!star || (line + len) - star < 3) {
        s_bad++;
        return;
    }

    uint8_t cs = 0;
    for (char *p = line + 1; p < star; p++) cs ^= (uint8_t)*p;
    int hi = hexVal(star[1]), lo = hexVal(star[2]);
    if (hi < 0 || lo < 0 || cs != (uint8_t)((hi << 4) | lo)) {
        s_bad++;
        return;
    }
    s_ok++;

    *star = '\0';

    // Split on commas in place (empty fields kept as "")
    char *fields[NMEA_MAX_FIELDS];
    uint8_t n   = 0;
    char *p     = line + 1;
    fields[n++] = p;
    while (*p && n < NMEA_MAX_FIELDS) {
        if (*p == ',') {
            *p          = '\0';
            fields[n++] = p + 1;
        }
        p++;
    }

    // fields[0] = "GPRMC" / "GNRMC" / "GPGGA" ...
    if (strlen(fields[0]) != 5) return;
    const char *type = fields[0] + 2;
    if (strcmp(type, "RMC") == 0)
        handleRMC(fields, n);
    else if (strcmp(type, "GGA") == 0)
        handleGGA(fields, n);
}

// ═══════════════════════════════════════════════════════════════════════════
// Public API
// ═══════════════════════════════════════════════════════════════════════════

void initGps()
{
    // A full cycle (Modbus wait + LoRa TX) can block loop() for ~1 s; at
    // 9600 baud the default 256-byte RX buffer would overflow and drop
    // sentences. 1 KB comfortably holds several seconds of NMEA.
    Serial1.setRxBufferSize(1024);
    Serial1.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);
    Serial.printf("[INIT]  GPS UART1  RX=%d TX=%d baud=%d\n", GPS_RX_PIN, GPS_TX_PIN, GPS_BAUD);
}

void gpsPoll()
{
    while (Serial1.available()) {
        char c = (char)Serial1.read();
        s_chars++;

        if (c == '$') {
            s_inLine        = true;
            s_len           = 0;
            s_line[s_len++] = c;
        } else if (s_inLine) {
            if (c == '\r' || c == '\n') {
                if (s_len > 0) processLine(s_line, s_len);
                s_inLine = false;
                s_len    = 0;
            } else if (s_len < NMEA_LINE_MAX - 1) {
                s_line[s_len++] = c;
            } else {
                s_inLine = false;  // overlong garbage — drop it
                s_len    = 0;
            }
        }
    }
}

void gpsApply(MasterSensorRecord &r)
{
    gpsPoll();  // catch up on anything buffered during the soil read
    uint32_t now = millis();

    bool fresh  = s_havePos && (uint32_t)(now - s_posMs) <= GPS_FIX_MAX_AGE_MS;
    r.gps_valid = fresh ? 1 : 0;

    // Even without a live fix, report the last known position so a fixed
    // node still maps correctly; gps_valid tells the consumer it is stale.
    if (s_havePos) {
        r.latitude  = (float)s_lat;
        r.longitude = (float)s_lon;
    }

    if (!fresh) {
        // Informational only — Node B does not block irrigation on this bit.
        r.health_flag |= HEALTH_NODEA_GPS_FAULT;
    }

    if (s_haveTime && (uint32_t)(now - s_timeMs) <= GPS_TIME_MAX_AGE_MS) {
        r.timestamp_epoch = s_epochAtFix + (now - s_timeMs) / 1000UL;
        r.timestamp_valid = 1;
    }
}

GpsStatus gpsGetStatus()
{
    uint32_t now = millis();
    GpsStatus s;
    s.fixValid     = s_havePos && (uint32_t)(now - s_posMs) <= GPS_FIX_MAX_AGE_MS;
    s.timeValid    = s_haveTime && (uint32_t)(now - s_timeMs) <= GPS_TIME_MAX_AGE_MS;
    s.satellites   = s_sats;
    s.hdop         = s_hdop;
    s.fixAgeMs     = s_havePos ? (uint32_t)(now - s_posMs) : UINT32_MAX;
    s.charsSeen    = s_chars;
    s.sentencesOk  = s_ok;
    s.sentencesBad = s_bad;
    return s;
}
