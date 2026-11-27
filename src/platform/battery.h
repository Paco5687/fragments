// Battery and charging state from the PocketCHIP's AXP209 power chip.
#ifndef FRAGMENTS_PLATFORM_BATTERY_H
#define FRAGMENTS_PLATFORM_BATTERY_H

namespace fr {

struct BatteryStatus {
    bool valid;            // false: no information available, show nothing
    int percent;           // 0..100 from the chip's fuel gauge
    bool charging;         // the battery is being charged
    bool external_power;   // USB / charger power is present
    float volts;           // battery voltage, 0 if unknown
    const char* source;    // where the numbers came from (for diagnostics)
};

// Reads the AXP209 over I2C (read-only, three or five single-register reads).
// If that is not possible it falls back to the status files written by the
// image's chip-battery-status service.  Takes about a millisecond; call it
// every 15 seconds or so, not every frame.
bool read_battery(BatteryStatus* out);

}  // namespace fr

#endif
