// sbh20_interface — ESP32 implementation of the Intex PureSpa SB-H20
// 3-wire serial bus.
//
// Protocol documentation (16-bit MSB-first frames, 100 kHz clock, inverted
// data, LATCH-delimited, button-by-low-pulse) is from the header docblock
// of jnsbyr/esp8266-intexsbh20. The concrete button-telegram codes, LED
// masks and 7-segment glyphs below are taken from
// RealByron/PicoW-Intex-PureSpa (MIT). Everything else (ISR layout, ESP32
// pinMode choices, accumulator/debounce logic) is fresh code for this
// project.

#include "sbh20_interface.h"

#include <Arduino.h>
#include <ArduinoLog.h>
#include <esp32-hal.h>
#include <esp_rom_sys.h>

#include "app_config.h"

// ---------------------------------------------------------------------------
// Protocol constants
// ---------------------------------------------------------------------------
namespace {

// Switch telegrams — the mainboard cycles through these to ask "is this
// button being pressed?". Responding with a low pulse on DATA right after
// LATCH confirms the press.
constexpr uint16_t switch_filter = 0x0102;
constexpr uint16_t switch_heater = 0x8100;
constexpr uint16_t switch_up     = 0x1100;
constexpr uint16_t switch_down   = 0x0180;
constexpr uint16_t switch_bubble = 0x0108;
constexpr uint16_t switch_power  = 0x0500;

// LED telegram identification + bit meanings inside one.
constexpr uint16_t led_telegram_flag = 0x4000;  // bit 14 set → LED frame
constexpr uint16_t led_bit_power     = 0x0001;
constexpr uint16_t led_bit_heater    = 0x0080;
constexpr uint16_t led_bit_standby   = 0x0200;  // "heater reached setpoint"
constexpr uint16_t led_bit_bubble    = 0x0400;
constexpr uint16_t led_bit_filter    = 0x1000;

// 7-segment display telegram: one of these digit-select bits is set.
constexpr uint16_t digit_select_mask = 0x0864;
constexpr uint16_t digit_select_1    = 0x0040;
constexpr uint16_t digit_select_2    = 0x0020;
constexpr uint16_t digit_select_3    = 0x0800;
constexpr uint16_t digit_select_4    = 0x0004;

// Segment bit mask (A|B|C|D|E|F|G combined).
constexpr uint16_t segment_mask = 0x36D8;

struct SegmentGlyph { uint8_t value; uint16_t pattern; };

// Only 0-9 + 'E' are needed — 'E' lets us recognise the "Exx" error display.
constexpr SegmentGlyph segment_table[] = {
  {0x0, 0x36C8}, {0x1, 0x1200}, {0x2, 0x3490}, {0x3, 0x3610},
  {0x4, 0x1218}, {0x5, 0x2618}, {0x6, 0x2698}, {0x7, 0x3200},
  {0x8, 0x36D8}, {0x9, 0x3618}, {0xE, 0x2498},
};
constexpr uint8_t glyph_blank = 0xB;

uint8_t decode_glyph(uint16_t frame) {
  const uint16_t masked = frame & segment_mask;
  if (masked == 0) return glyph_blank;
  for (const auto& g : segment_table) {
    if (g.pattern == masked) return g.value;
  }
  return glyph_blank;
}

// Button hold duration. The mainboard acks a press once its internal
// buzzer fires (≈ 500 ms). We pulse on every matching telegram until the
// counter drains, which under normal bus timing covers that window.
constexpr uint8_t  press_frames_required  = 24;
constexpr size_t   button_queue_capacity  = 8;
// How many stable 4-digit samples before we commit a value. At ~5 samples
// per 21 ms cycle this converges in <15 ms.
constexpr uint8_t  stable_confirm_frames  = 3;
// Frames after a fully blank display during which we interpret the next
// stable reading as the target setpoint (blink = setpoint shown).
constexpr uint8_t  blink_follow_frames    = 4;

// ---------------------------------------------------------------------------
// ISR-shared state
// ---------------------------------------------------------------------------
volatile uint16_t isr_bits          = 0;
volatile uint8_t  isr_bit_count     = 0;
volatile uint16_t isr_frame         = 0;
volatile bool     isr_frame_pending = false;
volatile uint32_t isr_frames_total  = 0;
volatile uint32_t isr_frames_dropped = 0;

volatile uint16_t isr_inject_target   = 0;  // telegram to respond to, or 0
volatile bool     isr_inject_consumed = false;  // set by ISR after a pulse

portMUX_TYPE isr_mux = portMUX_INITIALIZER_UNLOCKED;

// ---------------------------------------------------------------------------
// Main-thread state
// ---------------------------------------------------------------------------
struct PendingButton {
  uint16_t telegram;
  uint8_t  remaining;
};

PendingButton button_queue[button_queue_capacity];
size_t        button_queue_size = 0;

sbh20::Status current_status;

uint8_t digit_buffer[4] = {glyph_blank, glyph_blank, glyph_blank, glyph_blank};
uint8_t digit_stable[4] = {glyph_blank, glyph_blank, glyph_blank, glyph_blank};
uint8_t stable_counter  = 0;
uint8_t blink_window    = 0;

// ---------------------------------------------------------------------------
// ISRs
// ---------------------------------------------------------------------------
void IRAM_ATTR clock_isr() {
  if (isr_bit_count < 16) {
    const int level = digitalRead(app_config::pin_bus_data);
    isr_bits = static_cast<uint16_t>((isr_bits << 1) | (level & 1));
    isr_bit_count++;
  }
}

void IRAM_ATTR latch_isr() {
  if (isr_bit_count == 16) {
    const uint16_t frame = static_cast<uint16_t>(~isr_bits);

    if (isr_inject_target != 0 && frame == isr_inject_target) {
      // Pull DATA low for ~2 µs. Open-drain means writing HIGH afterwards
      // simply releases the line back to the bus.
      digitalWrite(app_config::pin_bus_data, LOW);
      esp_rom_delay_us(2);
      digitalWrite(app_config::pin_bus_data, HIGH);
      isr_inject_consumed = true;
    }

    if (isr_frame_pending) {
      isr_frames_dropped++;
    } else {
      isr_frame = frame;
      isr_frame_pending = true;
    }
    isr_frames_total++;
  }
  isr_bits      = 0;
  isr_bit_count = 0;
}

// ---------------------------------------------------------------------------
// Decoding helpers (main thread)
// ---------------------------------------------------------------------------
bool pop_frame(uint16_t& out) {
  bool got = false;
  portENTER_CRITICAL(&isr_mux);
  if (isr_frame_pending) {
    out = isr_frame;
    isr_frame_pending = false;
    got = true;
  }
  portEXIT_CRITICAL(&isr_mux);
  return got;
}

void apply_led_frame(uint16_t frame) {
  current_status.power_on       = frame & led_bit_power;
  current_status.filter_on      = frame & led_bit_filter;
  current_status.bubble_on      = frame & led_bit_bubble;
  const bool heater_solid   = frame & led_bit_heater;
  const bool heater_standby = frame & led_bit_standby;
  current_status.heater_on      = heater_solid || heater_standby;
  current_status.heating_active = heater_solid && !heater_standby;
}

void commit_stable_display() {
  const bool all_blank =
      digit_stable[0] == glyph_blank &&
      digit_stable[1] == glyph_blank &&
      digit_stable[2] == glyph_blank &&
      digit_stable[3] == glyph_blank;

  if (all_blank) {
    // Display is blanked mid-blink — next stable value will be the target.
    blink_window = blink_follow_frames;
    return;
  }

  // Error display: leftmost glyph is 'E'. Tail digits encode the code.
  if (digit_stable[1] == 0xE) {
    int code = 0;
    for (int i = 2; i < 4; ++i) {
      if (digit_stable[i] > 9) { code = -1; break; }
      code = code * 10 + digit_stable[i];
    }
    if (code >= 0) {
      current_status.error_code = static_cast<uint8_t>(code);
      current_status.is_fresh = true;
    }
    return;
  }

  // Pure numeric display — 3 digits of temperature, e.g. " 37".
  int value = 0;
  bool ok = true;
  for (int i = 1; i < 4; ++i) {
    const uint8_t d = digit_stable[i];
    if (d == glyph_blank) continue;       // leading space
    if (d > 9) { ok = false; break; }
    value = value * 10 + d;
  }
  if (!ok) return;

  if (blink_window > 0) {
    current_status.target_temp_c = static_cast<int8_t>(value);
    blink_window--;
  } else {
    current_status.water_temp_c = static_cast<uint8_t>(value);
  }
  current_status.error_code = 0;
  current_status.is_fresh = true;
}

void apply_digit_frame(uint16_t frame) {
  const uint16_t select = frame & digit_select_mask;
  int index = -1;
  if      (select == digit_select_1) index = 0;
  else if (select == digit_select_2) index = 1;
  else if (select == digit_select_3) index = 2;
  else if (select == digit_select_4) index = 3;
  else return;

  digit_buffer[index] = decode_glyph(frame);
  if (index != 3) return;

  bool same_as_stable = true;
  for (int i = 0; i < 4; ++i) {
    if (digit_buffer[i] != digit_stable[i]) same_as_stable = false;
  }

  if (!same_as_stable) {
    for (int i = 0; i < 4; ++i) digit_stable[i] = digit_buffer[i];
    stable_counter = 1;
    return;
  }

  if (stable_counter < stable_confirm_frames) {
    stable_counter++;
    if (stable_counter == stable_confirm_frames) commit_stable_display();
  }
}

}  // namespace

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------
bool Sbh20Interface::begin() {
  // CLK and LATCH are input-only from our side. DATA must be high-Z most
  // of the time and briefly pulled low during an injection — open-drain is
  // exactly the right mode (writing HIGH = release, writing LOW = assert).
  pinMode(app_config::pin_bus_clock, INPUT);
  pinMode(app_config::pin_bus_latch, INPUT);
  pinMode(app_config::pin_bus_data,  OUTPUT_OPEN_DRAIN);
  digitalWrite(app_config::pin_bus_data, HIGH);

  attachInterrupt(app_config::pin_bus_clock, clock_isr, RISING);
  attachInterrupt(app_config::pin_bus_latch, latch_isr, RISING);

  Log.notice(F("sbh20_interface: CLK=%d DATA=%d LATCH=%d" CR),
             app_config::pin_bus_clock, app_config::pin_bus_data,
             app_config::pin_bus_latch);
  return true;
}

void Sbh20Interface::loop() {
  uint16_t frame;
  while (pop_frame(frame)) {
    if (frame & led_telegram_flag) {
      apply_led_frame(frame);
    } else if (frame & digit_select_mask) {
      apply_digit_frame(frame);
    }
    // Switch telegrams and the CUE frame (0x0100) are not decoded here —
    // they only matter to the injection path, which runs in the ISR.
  }

  // Drain the button queue: advance the head whenever the ISR has
  // performed a pulse, and swap in the next telegram once exhausted.
  if (button_queue_size > 0) {
    if (isr_inject_consumed) {
      isr_inject_consumed = false;
      PendingButton& head = button_queue[0];
      if (head.remaining > 0) head.remaining--;
      if (head.remaining == 0) {
        for (size_t i = 1; i < button_queue_size; ++i) {
          button_queue[i - 1] = button_queue[i];
        }
        button_queue_size--;
        isr_inject_target = (button_queue_size > 0)
            ? button_queue[0].telegram : 0;
      }
    } else if (isr_inject_target == 0) {
      isr_inject_target = button_queue[0].telegram;
    }
  }
}

sbh20::Status Sbh20Interface::latest_status() const {
  return current_status;
}

bool Sbh20Interface::queue_button(sbh20::Button button) {
  if (button_queue_size >= button_queue_capacity) {
    Log.warning(F("sbh20_interface: button queue full, dropping press" CR));
    return false;
  }
  uint16_t telegram = 0;
  switch (button) {
    case sbh20::Button::power:            telegram = switch_power;  break;
    case sbh20::Button::filter_pump:      telegram = switch_filter; break;
    case sbh20::Button::heater:           telegram = switch_heater; break;
    case sbh20::Button::bubble:           telegram = switch_bubble; break;
    case sbh20::Button::temperature_up:   telegram = switch_up;     break;
    case sbh20::Button::temperature_down: telegram = switch_down;   break;
  }
  button_queue[button_queue_size++] = {telegram, press_frames_required};
  if (isr_inject_target == 0) isr_inject_target = telegram;
  Log.notice(F("sbh20_interface: queued telegram 0x%04X" CR), telegram);
  return true;
}

size_t Sbh20Interface::pending_button_count() const {
  return button_queue_size;
}
