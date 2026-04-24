#pragma once

// Persistent configuration: WiFi credentials + MQTT broker details.
// Stored as JSON on LittleFS. First-run values are collected via the
// WiFiManager captive portal, then written back to the filesystem.

#include <Arduino.h>

struct SpaConfig {
  String wifi_ssid;
  String wifi_password;
  String mqtt_host;
  uint16_t mqtt_port    = 1883;
  String mqtt_user;
  String mqtt_password;
  String device_hostname = "purespa";
};

class ConfigStore {
 public:
  // Loads config from LittleFS. Returns false if the file does not exist
  // or is malformed — caller should then launch the captive portal.
  bool load();

  // Persists the current in-memory config to LittleFS.
  bool save() const;

  // Runs the WiFiManager captive portal to collect missing fields,
  // updates `config_` in place and persists. Blocks until the user
  // completes setup or the portal times out.
  bool run_setup_portal();

  const SpaConfig& config() const { return config_; }
  SpaConfig& mutable_config() { return config_; }

 private:
  SpaConfig config_;
};
