#pragma once
#include <Arduino.h>
#include <WebServer.h>
#include "SpaProtocol.h"

class NetworkManager {
public:
    static NetworkManager& instance();

    void begin();
    void loop();

private:
    NetworkManager() = default;

    void setupRoutes();
    void serveStatic(const String& url);
    void handleApiState();
    void handleApiCommand();
    void handleApiConfigMqttGet();
    void handleApiConfigMqttPost();
    void handleApiWifiReset();
    void handleNotFound();

    WebServer _server{80};
};
