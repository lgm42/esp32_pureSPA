#pragma once
#include <Arduino.h>
#include <PubSubClient.h>
#include <WiFi.h>
#include <functional>
#include "Config.h"
#include "SpaProtocol.h"

class MqttManager {
public:
    static MqttManager& instance();

    void begin();
    void loop();
    void publishState(const SpaState& s);

    // À appeler après modification de la config MQTT pour reconnecter.
    void applyConfig();

private:
    MqttManager() = default;

    void connect();
    void subscribe();
    static void onMessage(char* topic, byte* payload, unsigned int length);

    // Auto-découverte HA : publie la config de chaque entité, avec le
    // même bloc "device" partout pour que HA les regroupe en un seul
    // équipement. Republiée à chaque connexion (retenue côté broker),
    // ce qui la restaure après un redémarrage de HA.
    void publishDiscovery();
    void publishEntity(const char* component, const char* objectId,
                       const char* specificJson);

    char _devId[13] = {0};   // suffixe unique dérivé de la MAC

    WiFiClient   _wifiClient;
    PubSubClient _mqtt{_wifiClient};
    uint32_t     _lastReconnect = 0;
    uint32_t     _lastFullPublish = 0;
};
