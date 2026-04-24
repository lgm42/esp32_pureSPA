#include "ha_bridge.h"

#include <ArduinoLog.h>
#include <HomeAssistantManager.h>
#include <WiFi.h>

#include "app_config.h"

// The HomeAssistantManager command callback is a parameter-less `void()`.
// Each switch command is therefore treated as a toggle request, which maps
// cleanly onto the SB-H20 hardware where every function is a toggle button.

namespace {

// Static SpaController pointer for the trampoline callbacks. Only one
// HaBridge instance is ever created.
SpaController* g_spa = nullptr;

void on_cmd_power()  { if (g_spa) g_spa->set_power (!g_spa->status().power_on); }
void on_cmd_filter() { if (g_spa) g_spa->set_filter(!g_spa->status().filter_on); }
void on_cmd_heater() { if (g_spa) g_spa->set_heater(!g_spa->status().heater_on); }
void on_cmd_bubble() { if (g_spa) g_spa->set_bubble(!g_spa->status().bubble_on); }
void on_cmd_temp_up()   { if (g_spa) g_spa->bump_target_temperature(+1); }
void on_cmd_temp_down() { if (g_spa) g_spa->bump_target_temperature(-1); }

}  // namespace

HaBridge::~HaBridge() {
  // HomeAssistantManager owns neither the entities we allocated nor the
  // manager itself in the usage pattern above, so we clean them up here.
  delete bs_heating_;
  delete sn_rssi_;
  delete sn_error_code_;
  delete sn_target_temp_;
  delete sn_water_temp_;
  delete btn_temp_down_;
  delete btn_temp_up_;
  delete sw_bubble_;
  delete sw_heater_;
  delete sw_filter_;
  delete sw_power_;
  delete manager_;
}

bool HaBridge::begin(const SpaConfig& config) {
  g_spa = &spa_;

  manager_ = new HA::Manager(config.wifi_ssid.c_str(),
                             config.wifi_password.c_str(),
                             config.mqtt_host.c_str(),
                             LOG_LEVEL_NOTICE);
  manager_->setMqttPort(config.mqtt_port);
  if (!config.mqtt_user.isEmpty()) {
    manager_->setMqttCredentials(config.mqtt_user.c_str(),
                                 config.mqtt_password.c_str());
  }

  sw_power_   = new HA::Switch::Generic(manager_, "Power");
  sw_filter_  = new HA::Switch::Generic(manager_, "Filter pump");
  sw_heater_  = new HA::Switch::Generic(manager_, "Heater");
  sw_bubble_  = new HA::Switch::Generic(manager_, "Bubble");

  sw_power_ ->setCommandCallback(on_cmd_power);
  sw_filter_->setCommandCallback(on_cmd_filter);
  sw_heater_->setCommandCallback(on_cmd_heater);
  sw_bubble_->setCommandCallback(on_cmd_bubble);

  btn_temp_up_   = new HA::Button::Generic(manager_, "Temperature up");
  btn_temp_down_ = new HA::Button::Generic(manager_, "Temperature down");
  btn_temp_up_  ->setCommandCallback(on_cmd_temp_up);
  btn_temp_down_->setCommandCallback(on_cmd_temp_down);

  // SensorClass enum values below (HA::Temperature / HA::None /
  // HA::SignalStrength) track the library's header — adjust the names if
  // the version pinned in platformio.ini exposes different identifiers.
  sn_water_temp_  = new HA::Sensor::Generic(manager_, "Water temperature",
                                            HA::Temperature);
  sn_target_temp_ = new HA::Sensor::Generic(manager_, "Target temperature",
                                            HA::Temperature);
  sn_error_code_  = new HA::Sensor::Generic(manager_, "Error code",
                                            HA::None);
  sn_rssi_        = new HA::Sensor::Generic(manager_, "WiFi RSSI",
                                            HA::SignalStrength);

  bs_heating_ = new HA::BinarySensor::Generic(manager_, "Heating active",
                                              "heat");

  return manager_->begin(app_config::device_name,
                         app_config::manufacturer,
                         app_config::model,
                         app_config::firmware_version);
}

void HaBridge::loop() {
  if (!manager_) return;
  manager_->loop();

  const uint32_t now = millis();
  if (now - last_diag_ms_ >= 10'000) {
    last_diag_ms_ = now;
    publish_diagnostics();
  }
}

void HaBridge::publish_diagnostics() {
  if (WiFi.isConnected()) {
    sn_rssi_->setValue(static_cast<float>(WiFi.RSSI()), 0);
  }
}

void HaBridge::publish_status(const sbh20::Status& status) {
  if (!manager_) return;

  sw_power_ ->setValue(status.power_on);
  sw_filter_->setValue(status.filter_on);
  sw_heater_->setValue(status.heater_on);
  sw_bubble_->setValue(status.bubble_on);

  bs_heating_->setValue(status.heating_active);

  if (!status.is_fresh) return;
  sn_water_temp_->setValue(static_cast<float>(status.water_temp_c), 0);
  sn_error_code_->setValue(static_cast<float>(status.error_code), 0);
  // The mainboard reports -99 until the user sets a target for the first
  // time. Don't republish that sentinel — HA would just display -99.
  if (status.is_target_known()) {
    sn_target_temp_->setValue(static_cast<float>(status.target_temp_c), 0);
  }
}
