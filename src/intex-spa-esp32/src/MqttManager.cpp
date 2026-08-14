#include "MqttManager.h"
#include "ConfigStore.h"
#include "SpaLog.h"
#include <string.h>

MqttManager& MqttManager::instance() {
    static MqttManager inst;
    return inst;
}

void MqttManager::begin() {
    const MqttConfig& m = ConfigStore::instance().mqtt();
    _mqtt.setServer(m.server, m.port);
    _mqtt.setKeepAlive(30);
    _mqtt.setCallback(onMessage);
    connect();
}

void MqttManager::applyConfig() {
    const MqttConfig& m = ConfigStore::instance().mqtt();
    if (_mqtt.connected()) _mqtt.disconnect();
    _mqtt.setServer(m.server, m.port);
    _lastReconnect = 0; // force reconnect au prochain loop()
}

void MqttManager::connect() {
    if (WiFi.status() != WL_CONNECTED) return;

    const MqttConfig& m = ConfigStore::instance().mqtt();
    LOG_PRINTF("[MQTT] Connecting to %s:%u ", m.server, m.port);

    bool ok;
    if (strlen(m.user) > 0) {
        ok = _mqtt.connect(m.clientId, m.user, m.password,
                           MQTT_PUB_WIFI_STATE, 1, true, "offline");
    } else {
        ok = _mqtt.connect(m.clientId, nullptr, nullptr,
                           MQTT_PUB_WIFI_STATE, 1, true, "offline");
    }

    if (ok) {
        LOG_PRINTLN("OK");
        _mqtt.publish(MQTT_PUB_WIFI_STATE, "online", true);
        subscribe();

        // Publication état complet au démarrage
        publishState(SpaProtocol::instance().getState());
    } else {
        LOG_PRINTF("FAILED rc=%d\n", _mqtt.state());
    }
}

void MqttManager::subscribe() {
    _mqtt.subscribe(MQTT_SUB_CMD_POWER);
    _mqtt.subscribe(MQTT_SUB_CMD_FILTER);
    _mqtt.subscribe(MQTT_SUB_CMD_HEATER);
    _mqtt.subscribe(MQTT_SUB_CMD_BUBBLE);
    _mqtt.subscribe(MQTT_SUB_CMD_TEMP);
}

void MqttManager::onMessage(char* topic, byte* payload, unsigned int len) {
    char msg[32] = {0};
    if (len >= sizeof(msg)) len = sizeof(msg) - 1;
    memcpy(msg, payload, len);

    LOG_PRINTF("[MQTT] RX %s = %s\n", topic, msg);

    auto& spa = SpaProtocol::instance();

    if (strcmp(topic, MQTT_SUB_CMD_POWER) == 0)
        spa.cmdPower(strcmp(msg, "on") == 0);
    else if (strcmp(topic, MQTT_SUB_CMD_FILTER) == 0)
        spa.cmdFilter(strcmp(msg, "on") == 0);
    else if (strcmp(topic, MQTT_SUB_CMD_HEATER) == 0)
        spa.cmdHeater(strcmp(msg, "on") == 0);
    else if (strcmp(topic, MQTT_SUB_CMD_BUBBLE) == 0)
        spa.cmdBubble(strcmp(msg, "on") == 0);
    else if (strcmp(topic, MQTT_SUB_CMD_TEMP) == 0)
        spa.cmdSetTemp(atoi(msg));
}

void MqttManager::publishState(const SpaState& s) {
    if (!_mqtt.connected()) return;

    _mqtt.publish(MQTT_PUB_POWER,  s.power  ? "on" : "off", true);
    _mqtt.publish(MQTT_PUB_FILTER, s.filter ? "on" : "off", true);
    _mqtt.publish(MQTT_PUB_BUBBLE, s.bubble ? "on" : "off", true);

    const char* heaterStr = s.heater
        ? (s.heatReached ? "standby" : "on")
        : "off";
    _mqtt.publish(MQTT_PUB_HEATER, heaterStr, true);

    char buf[8];
    snprintf(buf, sizeof(buf), "%d", s.tempActual);
    _mqtt.publish(MQTT_PUB_TEMP_ACT, buf, true);

    snprintf(buf, sizeof(buf), "%d", s.tempSet);
    _mqtt.publish(MQTT_PUB_TEMP_SET, buf, true);

    snprintf(buf, sizeof(buf), "%d", WiFi.RSSI());
    _mqtt.publish(MQTT_PUB_WIFI_RSSI, buf, false);
}

void MqttManager::loop() {
    if (!_mqtt.connected()) {
        uint32_t now = millis();
        if (now - _lastReconnect > MQTT_RECONNECT_INTERVAL_MS) {
            _lastReconnect = now;
            connect();
        }
        return;
    }
    _mqtt.loop();

    // Publication périodique complète (keepalive état)
    uint32_t now = millis();
    if (now - _lastFullPublish > MQTT_PUBLISH_INTERVAL_MS) {
        _lastFullPublish = now;
        publishState(SpaProtocol::instance().getState());
    }
}
