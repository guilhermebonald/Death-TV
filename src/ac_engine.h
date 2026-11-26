#pragma once

#include <stdint.h>

// Air conditioners. Unlike a TV remote, an AC remote sends the whole state
// (power, mode, temperature, fan, swing) on every key, and the unit takes it
// as a whole. The protocols come from IRremoteESP8266's IRac.

enum AcMode : uint8_t { AC_COOL = 0, AC_HEAT, AC_AUTO, AC_DRY, AC_FAN, AC_MODE_N };
enum AcFan : uint8_t { AC_FAN_AUTO = 0, AC_FAN_LOW, AC_FAN_MID, AC_FAN_HIGH, AC_FAN_N };

static constexpr uint8_t kAcTempMin = 16;
static constexpr uint8_t kAcTempMax = 30;

struct AcState {
    uint8_t brand;
    uint8_t power;  // 0 off, 1 on
    uint8_t mode;   // AcMode
    uint8_t temp;   // Celsius
    uint8_t fan;    // AcFan
    uint8_t swing;  // 0 fixed, 1 moving
};

int ac_count();
const char* ac_name(int brand);
const char* ac_sub(int brand);
// True when an earlier entry sends the same protocol and model (the search
// skips it, the list still shows the name).
bool ac_repeat(int brand);
const char* ac_mode_name(uint8_t mode);
const char* ac_fan_name(uint8_t fan);
// Sends the state. False when the brand is not built in.
bool ac_send(const AcState& state);
// A sane state: off, cooling at 24, fan auto, no swing.
AcState ac_default(uint8_t brand);
