#pragma once
#include <Arduino.h>
#include "Config.h"

// Persistance NVS (Preferences) pour la configuration runtime modifiable.
// WiFi : géré par WiFiManager (stocke SSID/pass dans sa propre partition NVS).
// MQTT : stocké ici, modifiable via l'API web /api/config/mqtt.
struct MqttConfig {
    char     server[64];
    uint16_t port;
    char     user[32];
    char     password[32];
    char     clientId[32];
};

class ConfigStore {
public:
    static ConfigStore& instance();

    // Charge la config MQTT depuis NVS (avec fallback sur les défauts du Config.h).
    void load();

    // Sauvegarde la config MQTT dans NVS.
    void saveMqtt(const MqttConfig& cfg);

    // Efface toute la config (utilisé par le reset usine).
    void clear();

    const MqttConfig& mqtt() const { return _mqtt; }

private:
    ConfigStore() = default;
    MqttConfig _mqtt;
};
