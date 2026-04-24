#include "web_ui.h"

#include <ArduinoJson.h>
#include <ArduinoLog.h>
#include <AsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>

#include "app_config.h"

namespace {

constexpr const char* index_path = "/www/index.html";

}  // namespace

WebUi::~WebUi() {
  delete ws_;
  delete server_;
}

bool WebUi::begin(uint16_t port) {
  server_ = new AsyncWebServer(port);
  ws_     = new AsyncWebSocket("/ws");

  ws_->onEvent([this](AsyncWebSocket*, AsyncWebSocketClient* client,
                      AwsEventType type, void* arg, uint8_t* data, size_t len) {
    switch (type) {
      case WS_EVT_CONNECT:
        Log.notice(F("web_ui: ws client %u connected" CR), client->id());
        client->text(status_to_json(spa_.status()));
        break;
      case WS_EVT_DISCONNECT:
        Log.notice(F("web_ui: ws client %u disconnected" CR), client->id());
        break;
      case WS_EVT_DATA: {
        auto* info = static_cast<AwsFrameInfo*>(arg);
        if (info->opcode == WS_TEXT && info->final && info->index == 0 &&
            info->len == len) {
          handle_ws_message(client, reinterpret_cast<const char*>(data), len);
        }
        break;
      }
      default:
        break;
    }
  });
  server_->addHandler(ws_);

  // Static assets. The SPA falls back to index.html for unknown paths so
  // deep links keep working.
  server_->serveStatic("/", LittleFS, app_config::web_root)
         .setDefaultFile("index.html");
  server_->onNotFound([](AsyncWebServerRequest* request) {
    request->send(LittleFS, index_path, "text/html");
  });

  server_->begin();
  Log.notice(F("web_ui: listening on port %d" CR), port);
  return true;
}

void WebUi::loop() {
  if (ws_) ws_->cleanupClients();
}

void WebUi::handle_ws_message(AsyncWebSocketClient* client,
                              const char* payload, size_t length) {
  JsonDocument doc;
  const DeserializationError err = deserializeJson(doc, payload, length);
  if (err) {
    Log.warning(F("web_ui: bad ws json: %s" CR), err.c_str());
    return;
  }

  const char* action = doc["action"] | "";
  if (!strcmp(action, "set_power"))   spa_.set_power  (doc["value"] | false);
  else if (!strcmp(action, "set_filter")) spa_.set_filter(doc["value"] | false);
  else if (!strcmp(action, "set_heater")) spa_.set_heater(doc["value"] | false);
  else if (!strcmp(action, "set_bubble")) spa_.set_bubble(doc["value"] | false);
  else if (!strcmp(action, "temp_up"))    spa_.bump_target_temperature(+1);
  else if (!strcmp(action, "temp_down"))  spa_.bump_target_temperature(-1);
  else if (!strcmp(action, "set_target")) spa_.set_target_temperature(doc["value"] | 0);
  else Log.warning(F("web_ui: unknown action '%s'" CR), action);

  client->text(status_to_json(spa_.status()));
}

String WebUi::status_to_json(const sbh20::Status& status) const {
  JsonDocument doc;
  doc["type"]            = "status";
  doc["fresh"]           = status.is_fresh;
  doc["power"]           = status.power_on;
  doc["filter"]          = status.filter_on;
  doc["heater"]          = status.heater_on;
  doc["heating_active"]  = status.heating_active;
  doc["bubble"]          = status.bubble_on;
  doc["water_temp_c"]    = status.water_temp_c;
  doc["error_code"]      = status.error_code;
  if (status.is_target_known()) {
    doc["target_temp_c"] = status.target_temp_c;
  }  // else omit — JS side shows "--"
  String out;
  serializeJson(doc, out);
  return out;
}

void WebUi::broadcast_status(const sbh20::Status& status) {
  if (!ws_ || ws_->count() == 0) return;
  ws_->textAll(status_to_json(status));
}
