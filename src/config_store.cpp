#include "config_store.h"

#include <ArduinoJson.h>
#include <ArduinoLog.h>
#include <LittleFS.h>
#include <WiFiManager.h>

#include "app_config.h"

namespace {

bool ensure_fs_mounted() {
  if (LittleFS.begin(false)) return true;
  Log.warning(F("LittleFS mount failed, formatting..." CR));
  return LittleFS.begin(true);
}

}  // namespace

bool ConfigStore::load() {
  if (!ensure_fs_mounted()) return false;

  File file = LittleFS.open(app_config::config_file_path, "r");
  if (!file) {
    Log.notice(F("No config file on LittleFS" CR));
    return false;
  }

  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, file);
  file.close();
  if (err) {
    Log.error(F("Config parse error: %s" CR), err.c_str());
    return false;
  }

  config_.wifi_ssid       = doc["wifi_ssid"]       | "";
  config_.wifi_password   = doc["wifi_password"]   | "";
  config_.mqtt_host       = doc["mqtt_host"]       | "";
  config_.mqtt_port       = doc["mqtt_port"]       | 1883;
  config_.mqtt_user       = doc["mqtt_user"]       | "";
  config_.mqtt_password   = doc["mqtt_password"]   | "";
  config_.device_hostname = doc["device_hostname"] | "purespa";

  return !config_.wifi_ssid.isEmpty();
}

bool ConfigStore::save() const {
  if (!ensure_fs_mounted()) return false;

  JsonDocument doc;
  doc["wifi_ssid"]       = config_.wifi_ssid;
  doc["wifi_password"]   = config_.wifi_password;
  doc["mqtt_host"]       = config_.mqtt_host;
  doc["mqtt_port"]       = config_.mqtt_port;
  doc["mqtt_user"]       = config_.mqtt_user;
  doc["mqtt_password"]   = config_.mqtt_password;
  doc["device_hostname"] = config_.device_hostname;

  File file = LittleFS.open(app_config::config_file_path, "w");
  if (!file) {
    Log.error(F("Cannot open config file for write" CR));
    return false;
  }
  const size_t written = serializeJson(doc, file);
  file.close();
  return written > 0;
}

bool ConfigStore::run_setup_portal() {
  WiFiManager portal;

  // Extra fields for MQTT. WiFiManager stores them as 40-char strings by
  // default, which is enough for hostnames and typical credentials.
  WiFiManagerParameter mqtt_host_param(
      "mqtt_host", "MQTT host", config_.mqtt_host.c_str(), 64);
  char port_buffer[8];
  snprintf(port_buffer, sizeof(port_buffer), "%u", config_.mqtt_port);
  WiFiManagerParameter mqtt_port_param(
      "mqtt_port", "MQTT port", port_buffer, 6);
  WiFiManagerParameter mqtt_user_param(
      "mqtt_user", "MQTT user", config_.mqtt_user.c_str(), 64);
  WiFiManagerParameter mqtt_password_param(
      "mqtt_password", "MQTT password", config_.mqtt_password.c_str(), 64);
  WiFiManagerParameter hostname_param(
      "hostname", "Device hostname", config_.device_hostname.c_str(), 32);

  portal.addParameter(&mqtt_host_param);
  portal.addParameter(&mqtt_port_param);
  portal.addParameter(&mqtt_user_param);
  portal.addParameter(&mqtt_password_param);
  portal.addParameter(&hostname_param);

  portal.setConfigPortalTimeout(300);  // 5 minutes

  const bool connected = portal.autoConnect(app_config::setup_ap_ssid,
                                            app_config::setup_ap_password);
  if (!connected) return false;

  config_.wifi_ssid       = WiFi.SSID();
  config_.wifi_password   = WiFi.psk();
  config_.mqtt_host       = mqtt_host_param.getValue();
  config_.mqtt_port       = static_cast<uint16_t>(atoi(mqtt_port_param.getValue()));
  config_.mqtt_user       = mqtt_user_param.getValue();
  config_.mqtt_password   = mqtt_password_param.getValue();
  config_.device_hostname = hostname_param.getValue();

  return save();
}
