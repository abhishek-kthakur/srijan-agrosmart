#pragma once

#include <stdint.h>
#include "structs.h"

// Snapshot of the GPS receiver state, for diagnostics/serial output only.
struct GpsStatus {
    bool     fixValid;        // live position fix within GPS_FIX_MAX_AGE_MS
    bool     timeValid;       // UTC time recovered within GPS_TIME_MAX_AGE_MS
    uint8_t  satellites;      // from GGA (0 if never seen)
    float    hdop;            // from GGA (99.9 if never seen)
    uint32_t fixAgeMs;        // ms since last valid position (UINT32_MAX if none)
    uint32_t charsSeen;       // raw bytes received from the module
    uint32_t sentencesOk;     // NMEA sentences with a valid checksum
    uint32_t sentencesBad;    // NMEA sentences that failed the checksum
};

void      initGps();                          // opens the GPS UART
void      gpsPoll();                          // drains the UART; call often (never blocks)
void      gpsApply(MasterSensorRecord &r);    // stamps position/time/health into a record
GpsStatus gpsGetStatus();
