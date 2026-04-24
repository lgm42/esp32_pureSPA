#pragma once

// Compile-time application configuration. Pin numbers, timings and feature
// flags live here so wiring choices can be changed without hunting through
// implementation files.

#include <Arduino.h>

namespace app_config {

// ---------------------------------------------------------------------------
// Pin mapping for an ESP32-S3 Super Mini.
// Any GPIO with interrupt support is fine; keep strapping pins (0, 45, 46)
// and the native USB pins (19, 20) off the bus.
// ---------------------------------------------------------------------------
constexpr uint8_t pin_bus_clock  = 3;   // panel <-> mainboard clock line
constexpr uint8_t pin_bus_data   = 4;   // bidirectional data line
constexpr uint8_t pin_bus_latch  = 5;   // chip-select / frame boundary
constexpr uint8_t pin_status_led = 21;  // varies across Super Mini clones — adjust if needed

// ---------------------------------------------------------------------------
// Identity
// ---------------------------------------------------------------------------
constexpr const char* device_name         = "PureSpa";
constexpr const char* firmware_version    = "0.1.0";
constexpr const char* manufacturer        = "esp32_pureSPA";
constexpr const char* model               = "Intex PureSpa SB-H20";
constexpr const char* setup_ap_ssid       = "PureSpa-Setup";
constexpr const char* setup_ap_password   = "";  // open AP for first boot

// ---------------------------------------------------------------------------
// Filesystem paths
// ---------------------------------------------------------------------------
constexpr const char* config_file_path    = "/config.json";
constexpr const char* web_root            = "/www";

// ---------------------------------------------------------------------------
// Networking / intervals (milliseconds)
// ---------------------------------------------------------------------------
constexpr uint32_t wifi_connect_timeout_ms = 30'000;
constexpr uint32_t ha_publish_period_ms    = 2'000;
constexpr uint32_t ws_broadcast_period_ms  = 1'000;
constexpr uint32_t watchdog_period_ms      = 10'000;

// ---------------------------------------------------------------------------
// Spa control limits
// ---------------------------------------------------------------------------
constexpr uint8_t target_temperature_min_c = 20;
constexpr uint8_t target_temperature_max_c = 40;

}  // namespace app_config
