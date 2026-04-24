#include "spa_controller.h"

#include <ArduinoLog.h>

#include "app_config.h"

bool SpaController::begin() {
  return bus_.begin();
}

void SpaController::loop() {
  bus_.loop();

  const sbh20::Status fresh = bus_.latest_status();
  const bool changed =
      fresh.power_on        != status_.power_on        ||
      fresh.filter_on       != status_.filter_on       ||
      fresh.heater_on       != status_.heater_on       ||
      fresh.heating_active  != status_.heating_active  ||
      fresh.bubble_on       != status_.bubble_on       ||
      fresh.water_temp_c    != status_.water_temp_c    ||
      fresh.target_temp_c   != status_.target_temp_c   ||
      fresh.error_code      != status_.error_code      ||
      fresh.is_fresh        != status_.is_fresh;

  if (changed) {
    status_ = fresh;
    if (status_cb_) status_cb_(status_);
  }
}

void SpaController::queue_toggle_if_needed(bool current, bool wanted,
                                           sbh20::Button button) {
  if (current == wanted) return;
  bus_.queue_button(button);
}

void SpaController::set_power(bool on) {
  queue_toggle_if_needed(status_.power_on, on, sbh20::Button::power);
}

void SpaController::set_filter(bool on) {
  queue_toggle_if_needed(status_.filter_on, on, sbh20::Button::filter_pump);
}

void SpaController::set_heater(bool on) {
  queue_toggle_if_needed(status_.heater_on, on, sbh20::Button::heater);
}

void SpaController::set_bubble(bool on) {
  queue_toggle_if_needed(status_.bubble_on, on, sbh20::Button::bubble);
}

void SpaController::bump_target_temperature(int8_t delta_c) {
  if (delta_c == 0) return;
  const sbh20::Button button = (delta_c > 0)
      ? sbh20::Button::temperature_up
      : sbh20::Button::temperature_down;
  const uint8_t steps = delta_c > 0 ? delta_c : -delta_c;
  for (uint8_t i = 0; i < steps; ++i) {
    bus_.queue_button(button);
  }
}

void SpaController::set_target_temperature(uint8_t target_c) {
  if (target_c < app_config::target_temperature_min_c ||
      target_c > app_config::target_temperature_max_c) {
    Log.warning(F("spa_controller: target %d C out of range" CR), target_c);
    return;
  }
  if (!status_.is_fresh || !status_.is_target_known()) {
    Log.warning(F("spa_controller: target not known yet, cannot chase setpoint" CR));
    return;
  }
  const int16_t delta = static_cast<int16_t>(target_c) - status_.target_temp_c;
  if (delta == 0) return;
  bump_target_temperature(static_cast<int8_t>(delta));
}
