#pragma once

#include <stdint.h>

// ═══════════════════════════════════════════════════════════════════════════
// cloud_types.h - records that travel from the decision task to the cloud task.
//
// Node B only; these never go over the radio, so they are deliberately NOT in the shared
// protocol headers (structs.h) that must stay identical on all three nodes.
// ═══════════════════════════════════════════════════════════════════════════

// One physical irrigation cycle: what was ordered against what Node C reports it delivered.
// Becomes one row of the Supabase `irrigation_events` table (Cloud_Backend/srijan_supabase.md).
struct CloudIrrigationEvent {
    char     event_id[24];          // = command_id (unique per cycle)
    char     command_id[24];
    char     decision_id[24];       // empty for a manual dose or a late feedback with no known decision
    uint32_t timestamp_epoch;       // 0 when no valid wall-clock time was available
    float    target_volume_l;       // litres ordered (litres delivered if the order is unknown)
    uint16_t max_runtime_sec;       // 0 = unknown
    uint8_t  zone_id;
    float    delivered_volume_l;
    float    flow_rate_lpm;
    uint16_t runtime_sec;
    float    battery_voltage;
    float    moisture_before;       // VWC % when the dose was ordered, NAN if unknown
    float    moisture_after;        // VWC % after stabilisation, NAN while not measured
    uint8_t  status_flag;           // IrrigationStatus
};
