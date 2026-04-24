// esp32_pureSPA — Home Assistant + local web UI bridge for the Intex
// PureSpa SB-H20. Orchestrates: config store, spa bus driver, controller,
// HA bridge, web UI and OTA.
//
// Protocol knowledge comes from jnsbyr/esp8266-intexsbh20 (MIT). See README.

#include <Arduino.h>
#include <ArduinoLog.h>
#include <ArduinoOTA.h>
#include <WiFi.h>

#include "app_config.h"
#include "config_store.h"
#include "ha_bridge.h"
#include "sbh20_interface.h"
#include "spa_controller.h"
#include "web_ui.h"

namespace {

ConfigStore     config_store;
Sbh20Interface  bus;
SpaController   spa(bus);
HaBridge        ha_bridge(spa);
WebUi           web_ui(spa);

uint32_t last_ha_publish_ms   = 0;
uint32_t last_ws_broadcast_ms = 0;

void setup_logging() {
  Serial.begin(115200);
  delay(50);
  Log.begin(LOG_LEVEL_NOTICE, &Serial);
  Log.setPrefix([](Print* p, int) { p->print(millis()); p->print(" "); });
}

void setup_ota() {
#ifndef DISABLE_OTA
  ArduinoOTA.setHostname(config_store.config().device_hostname.c_str());
  ArduinoOTA.onStart ([]() { Log.notice(F("OTA start" CR)); });
  ArduinoOTA.onEnd   ([]() { Log.notice(F("OTA end" CR)); });
  ArduinoOTA.onError ([](ota_error_t e) {
    Log.error(F("OTA error %d" CR), static_cast<int>(e));
  });
  ArduinoOTA.begin();
#endif
}

}  // namespace

void setup() {
  setup_logging();
  Log.notice(F("esp32_pureSPA booting" CR));

  if (!config_store.load()) {
    Log.notice(F("Entering setup portal..." CR));
    if (!config_store.run_setup_portal()) {
      Log.error(F("Setup portal timed out; restarting in 10s" CR));
      delay(10'000);
      ESP.restart();
    }
  }

  // HomeAssistantManager manages WiFi itself (it takes ssid+pass), so we
  // don't call WiFi.begin() here — just wait for it to be up inside
  // `HaBridge::begin()` via the manager's own blocking setup.

  if (!spa.begin()) {
    Log.error(F("Spa bus init failed" CR));
  }

  if (!ha_bridge.begin(config_store.config())) {
    Log.error(F("HA bridge init failed" CR));
  }

  if (!web_ui.begin()) {
    Log.error(F("Web UI init failed" CR));
  }

  setup_ota();

  spa.on_status_changed([](const sbh20::Status& s) {
    ha_bridge.publish_status(s);
    web_ui.broadcast_status(s);
  });
}

void loop() {
  const uint32_t now = millis();

  spa.loop();
  ha_bridge.loop();
  web_ui.loop();

#ifndef DISABLE_OTA
  ArduinoOTA.handle();
#endif

  // Safety net: periodic republish even if the change detector missed it,
  // so HA stays in sync after reconnects.
  if (now - last_ha_publish_ms >= app_config::ha_publish_period_ms) {
    last_ha_publish_ms = now;
    ha_bridge.publish_status(spa.status());
  }
  if (now - last_ws_broadcast_ms >= app_config::ws_broadcast_period_ms) {
    last_ws_broadcast_ms = now;
    web_ui.broadcast_status(spa.status());
  }
}
