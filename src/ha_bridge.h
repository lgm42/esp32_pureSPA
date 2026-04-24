#pragma once

// Home Assistant bridge built on top of dereibims/HomeAssistantManager.
// Creates the device + entities, relays HA commands into the SpaController,
// and pushes status changes back to HA via MQTT discovery.

#include "config_store.h"
#include "spa_controller.h"

// Forward declarations keep the heavy HomeAssistantManager headers out of
// this header (they drag in PubSubClient etc.). All the types are used
// in the .cpp only.
namespace HA {
class Manager;
namespace Sensor { class Generic; }
namespace BinarySensor { class Generic; }
namespace Switch { class Generic; }
namespace Button { class Generic; }
}  // namespace HA

class HaBridge {
 public:
  explicit HaBridge(SpaController& spa) : spa_(spa) {}
  ~HaBridge();

  // Instantiates all HA entities and starts the MQTT connection.
  // Must be called after WiFi is up.
  bool begin(const SpaConfig& config);

  // Drive MQTT keep-alive + discovery housekeeping.
  void loop();

  // Push a decoded snapshot to HA. Cheap if nothing changed (lib-level).
  void publish_status(const sbh20::Status& status);

 private:
  SpaController& spa_;

  HA::Manager*              manager_        = nullptr;

  HA::Switch::Generic*      sw_power_       = nullptr;
  HA::Switch::Generic*      sw_filter_      = nullptr;
  HA::Switch::Generic*      sw_heater_      = nullptr;
  HA::Switch::Generic*      sw_bubble_      = nullptr;

  HA::Button::Generic*      btn_temp_up_    = nullptr;
  HA::Button::Generic*      btn_temp_down_  = nullptr;

  HA::Sensor::Generic*      sn_water_temp_  = nullptr;
  HA::Sensor::Generic*      sn_target_temp_ = nullptr;
  HA::Sensor::Generic*      sn_error_code_  = nullptr;
  HA::Sensor::Generic*      sn_rssi_        = nullptr;

  HA::BinarySensor::Generic* bs_heating_    = nullptr;

  uint32_t last_diag_ms_ = 0;

  void publish_diagnostics();
};
