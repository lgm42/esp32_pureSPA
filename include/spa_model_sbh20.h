#pragma once

// Frame layout + button codes for the Intex PureSpa SB-H20 control bus.
//
// Source of truth: jnsbyr/esp8266-intexsbh20
//   https://github.com/jnsbyr/esp8266-intexsbh20
// The byte offsets, LED bit positions and button codes below must match
// what that firmware decodes/injects — if the spa mainboard is different,
// this is the only file that should need adjusting.

#include <cstdint>

namespace sbh20 {

// ---------------------------------------------------------------------------
// Bus timing
// ---------------------------------------------------------------------------
// Clock runs at ~100 kHz on the original bus. 16 bits per frame, MSB first,
// sampled on the rising CLK edge and committed on the rising LATCH edge.
constexpr uint32_t bus_clock_hz   = 100'000;
constexpr uint32_t frame_bit_count = 16;

// Abstract button identifier. The concrete 16-bit switch telegrams used to
// trigger each press live in sbh20_interface.cpp.
enum class Button : uint8_t {
  power,
  filter_pump,
  heater,
  bubble,
  temperature_up,
  temperature_down,
};

// Sentinel used by the mainboard in the target temperature field at power-up
// until the user sets it for the first time. Matches jnsbyr's observation.
constexpr int8_t target_temp_unknown = -99;

// ---------------------------------------------------------------------------
// Decoded snapshot of a single valid frame.
// ---------------------------------------------------------------------------
struct Status {
  bool    power_on         = false;
  bool    filter_on        = false;
  bool    heater_on        = false;   // heater requested
  bool    heating_active   = false;   // heating element actually powered
  bool    bubble_on        = false;
  uint8_t water_temp_c     = 0;
  int8_t  target_temp_c    = target_temp_unknown;
  uint8_t error_code       = 0;       // 0 = no error
  bool    is_fresh         = false;   // set true once a valid frame was seen

  bool is_target_known() const { return target_temp_c != target_temp_unknown; }
};

}  // namespace sbh20
