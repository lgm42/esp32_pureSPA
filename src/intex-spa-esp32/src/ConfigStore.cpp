#include "ConfigStore.h"
#include "SpaLog.h"
#include <Preferences.h>
#include <string.h>

static const char* NS_MQTT = "mqtt";

ConfigStore& ConfigStore::instance() {
    static ConfigStore inst;
    return inst;
}

void ConfigStore::load() {
    Preferences prefs;
    prefs.begin(NS_MQTT, true); // read-only

    String s  = prefs.getString("server",   MQTT_SERVER);
    uint16_t p = prefs.getUShort("port",    MQTT_PORT);
    String u  = prefs.getString("user",     MQTT_USER);
    String pw = prefs.getString("password", MQTT_PASSWORD);
    String id = prefs.getString("clientId", MQTT_CLIENT_ID);

    strlcpy(_mqtt.server,   s.c_str(),  sizeof(_mqtt.server));
    _mqtt.port = p;
    strlcpy(_mqtt.user,     u.c_str(),  sizeof(_mqtt.user));
    strlcpy(_mqtt.password, pw.c_str(), sizeof(_mqtt.password));
    strlcpy(_mqtt.clientId, id.c_str(), sizeof(_mqtt.clientId));

    prefs.end();

    LOG_PRINTF("[CFG] MQTT %s:%u user=%s id=%s\n",
               _mqtt.server, _mqtt.port, _mqtt.user, _mqtt.clientId);
}

void ConfigStore::saveMqtt(const MqttConfig& cfg) {
    Preferences prefs;
    prefs.begin(NS_MQTT, false); // RW
    prefs.putString("server",   cfg.server);
    prefs.putUShort("port",     cfg.port);
    prefs.putString("user",     cfg.user);
    prefs.putString("password", cfg.password);
    prefs.putString("clientId", cfg.clientId);
    prefs.end();

    _mqtt = cfg;
    LOG_PRINTLN("[CFG] MQTT config saved");
}

void ConfigStore::clear() {
    Preferences prefs;
    prefs.begin(NS_MQTT, false);
    prefs.clear();
    prefs.end();
    LOG_PRINTLN("[CFG] MQTT config cleared");
}
