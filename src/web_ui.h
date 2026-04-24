#pragma once

// Minimal local web UI:
//   - Static assets (index.html, style.css, app.js) served from LittleFS
//   - /ws WebSocket pushes status snapshots as JSON and receives commands
//
// Runs alongside the HA bridge so the spa can be controlled even if the
// MQTT broker or Home Assistant itself is unreachable.

#include "spa_controller.h"

class AsyncWebServer;
class AsyncWebSocket;
class AsyncWebSocketClient;

class WebUi {
 public:
  explicit WebUi(SpaController& spa) : spa_(spa) {}
  ~WebUi();

  bool begin(uint16_t port = 80);
  void loop();

  // Push current status to all connected WebSocket clients.
  void broadcast_status(const sbh20::Status& status);

 private:
  SpaController&   spa_;
  AsyncWebServer*  server_ = nullptr;
  AsyncWebSocket*  ws_     = nullptr;

  void handle_ws_message(AsyncWebSocketClient* client, const char* payload,
                         size_t length);
  String status_to_json(const sbh20::Status& status) const;
};
