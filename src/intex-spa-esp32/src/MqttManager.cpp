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
    _mqtt.setBufferSize(MQTT_BUFFER_SIZE);   // cf. Config.h : 256 o par défaut
    _mqtt.setCallback(onMessage);

    // Identifiant stable de l'équipement, dérivé de la MAC
    uint64_t mac = ESP.getEfuseMac();
    snprintf(_devId, sizeof(_devId), "%04X%08X",
             (uint16_t)(mac >> 32), (uint32_t)mac);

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
        publishDiscovery();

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

// ── Auto-découverte Home Assistant ───────────────────────────────────
// Chaque entité porte le MÊME bloc "dev" : c'est ce qui fait que HA les
// regroupe en un seul équipement au lieu d'entités éparpillées.
void MqttManager::publishEntity(const char* component, const char* objectId,
                                const char* specificJson) {
    char topic[128];
    snprintf(topic, sizeof(topic), "%s/%s/%s/%s/config",
             HA_DISCOVERY_PREFIX, component, _devId, objectId);

    char payload[768];
    int n = snprintf(payload, sizeof(payload),
        "{%s"
        ",\"uniq_id\":\"spa_%s_%s\""
        ",\"avty_t\":\"" MQTT_PUB_WIFI_STATE "\""
        ",\"pl_avail\":\"online\",\"pl_not_avail\":\"offline\""
        ",\"dev\":{\"ids\":[\"intexspa_%s\"],\"name\":\"" HA_DEVICE_NAME "\""
        ",\"mf\":\"" HA_DEVICE_MANUF "\",\"mdl\":\"" HA_DEVICE_MODEL "\""
        ",\"sw\":\"" HA_DEVICE_SW "\",\"cu\":\"http://%s\"}}",
        specificJson, _devId, objectId, _devId,
        WiFi.localIP().toString().c_str());

    if (n >= (int)sizeof(payload)) {
        LOG_PRINTF("[MQTT] discovery %s tronquee (%d o) - ignoree\n", objectId, n);
        return;
    }
    if (!_mqtt.publish(topic, payload, true)) {
        LOG_PRINTF("[MQTT] discovery %s REJETEE (%d o, buffer %d)\n",
                   objectId, n, MQTT_BUFFER_SIZE);
    }
}

void MqttManager::publishDiscovery() {
    LOG_PRINTF("[MQTT] Auto-decouverte HA (equipement %s)\n", _devId);

    publishEntity("switch", "power",
        "\"name\":\"Alimentation\",\"ic\":\"mdi:power\""
        ",\"stat_t\":\"" MQTT_PUB_POWER "\",\"cmd_t\":\"" MQTT_SUB_CMD_POWER "\""
        ",\"pl_on\":\"on\",\"pl_off\":\"off\"");

    publishEntity("switch", "filter",
        "\"name\":\"Filtration\",\"ic\":\"mdi:pump\""
        ",\"stat_t\":\"" MQTT_PUB_FILTER "\",\"cmd_t\":\"" MQTT_SUB_CMD_FILTER "\""
        ",\"pl_on\":\"on\",\"pl_off\":\"off\"");

    publishEntity("switch", "bubble",
        "\"name\":\"Bulles\",\"ic\":\"mdi:chart-bubble\""
        ",\"stat_t\":\"" MQTT_PUB_BUBBLE "\",\"cmd_t\":\"" MQTT_SUB_CMD_BUBBLE "\""
        ",\"pl_on\":\"on\",\"pl_off\":\"off\"");

    // Interrupteur sur le topic on/off strict : le topic "heater"
    // (on/standby/off) est exposé à part en diagnostic.
    publishEntity("switch", "heater",
        "\"name\":\"Chauffe\",\"ic\":\"mdi:thermometer-water\""
        ",\"stat_t\":\"" MQTT_PUB_HEATER_ON "\",\"cmd_t\":\"" MQTT_SUB_CMD_HEATER "\""
        ",\"pl_on\":\"on\",\"pl_off\":\"off\"");

    publishEntity("number", "tempset",
        "\"name\":\"Consigne\",\"ic\":\"mdi:thermometer-chevron-up\""
        ",\"stat_t\":\"" MQTT_PUB_TEMP_SET "\",\"cmd_t\":\"" MQTT_SUB_CMD_TEMP "\""
        ",\"min\":20,\"max\":40,\"step\":1,\"unit_of_meas\":\"\\u00b0C\""
        ",\"dev_cla\":\"temperature\",\"mode\":\"box\"");

    publishEntity("sensor", "tempact",
        "\"name\":\"Temperature eau\""
        ",\"stat_t\":\"" MQTT_PUB_TEMP_ACT "\""
        ",\"unit_of_meas\":\"\\u00b0C\",\"dev_cla\":\"temperature\""
        ",\"stat_cla\":\"measurement\"");

    publishEntity("sensor", "heatmode",
        "\"name\":\"Mode chauffe\",\"ic\":\"mdi:radiator\""
        ",\"stat_t\":\"" MQTT_PUB_HEATER "\",\"ent_cat\":\"diagnostic\"");

    publishEntity("sensor", "error",
        "\"name\":\"Erreur\",\"ic\":\"mdi:alert-circle\""
        ",\"stat_t\":\"" MQTT_PUB_ERROR "\",\"ent_cat\":\"diagnostic\"");

    publishEntity("sensor", "rssi",
        "\"name\":\"WiFi RSSI\""
        ",\"stat_t\":\"" MQTT_PUB_WIFI_RSSI "\""
        ",\"unit_of_meas\":\"dBm\",\"dev_cla\":\"signal_strength\""
        ",\"stat_cla\":\"measurement\",\"ent_cat\":\"diagnostic\"");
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
        // "standby" est un état rapporté, pas une commande : le spa n'a
        // qu'un bouton chauffe. Tout ce qui n'est pas "off" allume.
        spa.cmdHeater(strcmp(msg, "off") != 0);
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
    _mqtt.publish(MQTT_PUB_HEATER,    heaterStr, true);
    _mqtt.publish(MQTT_PUB_HEATER_ON, s.heater ? "on" : "off", true);

    char buf[8];
    // Ne rien publier tant que la valeur n'a pas été réellement lue :
    // mieux vaut une entité vide qu'un 0 pris pour une mesure.
    if (s.valid) {
        snprintf(buf, sizeof(buf), "%d", s.tempActual);
        _mqtt.publish(MQTT_PUB_TEMP_ACT, buf, true);
    }
    if (s.tempSetValid) {
        snprintf(buf, sizeof(buf), "%d", s.tempSet);
        _mqtt.publish(MQTT_PUB_TEMP_SET, buf, true);
    }

    _mqtt.publish(MQTT_PUB_ERROR, s.error[0] ? s.error : "ok", true);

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
