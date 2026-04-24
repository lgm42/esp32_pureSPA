#pragma once

// Glue layer: owns the spa state, accepts commands from HA / the web UI,
// and publishes status updates back to both. Keeping this separate from
// the protocol driver and the transports makes it easy to swap either.

#include <functional>

#include "sbh20_interface.h"
#include "spa_model_sbh20.h"

class SpaController {
 public:
  using StatusCallback = std::function<void(const sbh20::Status&)>;

  explicit SpaController(Sbh20Interface& bus) : bus_(bus) {}

  bool begin();
  void loop();

  // Commands — translate intent into the right sequence of button presses.
  void set_power(bool on);
  void set_filter(bool on);
  void set_heater(bool on);
  void set_bubble(bool on);
  void bump_target_temperature(int8_t delta_c);
  void set_target_temperature(uint8_t target_c);

  // Latest decoded snapshot (cached copy, refreshed from loop()).
  const sbh20::Status& status() const { return status_; }

  // Register to be notified whenever the status snapshot changes.
  void on_status_changed(StatusCallback cb) { status_cb_ = std::move(cb); }

 private:
  Sbh20Interface&          bus_;
  sbh20::Status            status_{};
  StatusCallback           status_cb_;

  void queue_toggle_if_needed(bool current, bool wanted, sbh20::Button button);
};
