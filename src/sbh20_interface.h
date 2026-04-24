#pragma once

// Low-level driver for the Intex PureSpa SB-H20 3-wire serial bus.
//
// Responsibilities:
//   - Sample clock + data with a GPIO ISR, reassemble frames, validate and
//     expose the latest decoded status snapshot.
//   - Accept a queue of button presses from higher layers and inject them
//     on the data line at the correct timing (matching jnsbyr's approach:
//     pull data low for a few microseconds after the relevant scan byte,
//     repeat until the mainboard confirms with a beep).
//
// This header is intentionally small: higher layers talk to the spa only
// through `latest_status()` and `queue_button()`. Everything bit-banged
// stays inside the .cpp.

#include "spa_model_sbh20.h"

class Sbh20Interface {
 public:
  // Configures GPIOs and attaches interrupts. Safe to call from setup().
  bool begin();

  // Must be called from loop(). Handles button queue, retries, timeouts.
  void loop();

  // Returns the most recently decoded frame. `is_fresh` is false until
  // the first valid frame is received.
  sbh20::Status latest_status() const;

  // Queues a single button press. Returns false if the internal queue is
  // full. Presses are applied one at a time and acknowledged via the next
  // status frame.
  bool queue_button(sbh20::Button button);

  // Pending button count — exposed for diagnostics / web UI.
  size_t pending_button_count() const;
};
