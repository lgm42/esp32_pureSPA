#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
#include "Config.h"
#include "SpaProtocol.h"
#include "ConfigStore.h"
#include "SpaLog.h"

#ifndef SPA_DEBUG_CALIBRATION
#include "MqttManager.h"
#include "NetworkManager.h"
#endif

// Champs custom WiFiManager pour la conf MQTT (saisis dans le portail captif).
// Statiques car WiFiManager garde des pointeurs vers leur buffer interne.
static WiFiManager        _wm;
static WiFiManagerParameter _pMqttServer  ("mqtt_server",  "MQTT server",        "", 63);
static WiFiManagerParameter _pMqttPort    ("mqtt_port",    "MQTT port",          "", 5);
static WiFiManagerParameter _pMqttUser    ("mqtt_user",    "MQTT user (opt.)",   "", 31);
static WiFiManagerParameter _pMqttPass    ("mqtt_pass",    "MQTT password (opt.)","", 31);
static WiFiManagerParameter _pMqttClient  ("mqtt_client",  "MQTT client ID",     "", 31);

static bool _shouldSaveMqtt = false;

static void onMqttParamsChanged() {
    _shouldSaveMqtt = true;
}

static void preloadMqttFields() {
    const MqttConfig& m = ConfigStore::instance().mqtt();
    _pMqttServer.setValue(m.server, sizeof(m.server) - 1);
    char portBuf[8];
    snprintf(portBuf, sizeof(portBuf), "%u", m.port);
    _pMqttPort.setValue(portBuf, sizeof(portBuf) - 1);
    _pMqttUser  .setValue(m.user,     sizeof(m.user)     - 1);
    _pMqttPass  .setValue(m.password, sizeof(m.password) - 1);
    _pMqttClient.setValue(m.clientId, sizeof(m.clientId) - 1);
}

static void persistMqttFieldsIfRequested() {
    if (!_shouldSaveMqtt) return;
    _shouldSaveMqtt = false;

    MqttConfig cfg = ConfigStore::instance().mqtt();
    strlcpy(cfg.server,   _pMqttServer.getValue(), sizeof(cfg.server));
    cfg.port = (uint16_t) atoi(_pMqttPort.getValue());
    if (cfg.port == 0) cfg.port = MQTT_PORT;
    strlcpy(cfg.user,     _pMqttUser  .getValue(), sizeof(cfg.user));
    strlcpy(cfg.password, _pMqttPass  .getValue(), sizeof(cfg.password));
    strlcpy(cfg.clientId, _pMqttClient.getValue(), sizeof(cfg.clientId));
    if (strlen(cfg.clientId) == 0) strlcpy(cfg.clientId, MQTT_CLIENT_ID, sizeof(cfg.clientId));

    ConfigStore::instance().saveMqtt(cfg);
}

static void setupOTA() {
    ArduinoOTA.setHostname(WIFI_HOSTNAME);
    // Décommenter pour protéger l'OTA par mot de passe :
    //   ArduinoOTA.setPassword("monMotDePasseOTA");
    // (et reporter la même valeur dans [env:esp32dev_ota] upload_flags --auth=)

    ArduinoOTA.onStart([]() {
        const char* type = (ArduinoOTA.getCommand() == U_FLASH) ? "firmware" : "filesystem";
        LOG_PRINTF("[OTA] Start update: %s\n", type);
    });
    ArduinoOTA.onEnd([]() {
        LOG_PRINTLN("[OTA] End - rebooting");
    });
    ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
        static unsigned int lastPct = 0;
        unsigned int pct = (progress * 100) / total;
        if (pct != lastPct && pct % 10 == 0) {
            lastPct = pct;
            LOG_PRINTF("[OTA] %u%%\n", pct);
        }
    });
    ArduinoOTA.onError([](ota_error_t error) {
        const char* msg = "unknown";
        switch (error) {
            case OTA_AUTH_ERROR:    msg = "auth";    break;
            case OTA_BEGIN_ERROR:   msg = "begin";   break;
            case OTA_CONNECT_ERROR: msg = "connect"; break;
            case OTA_RECEIVE_ERROR: msg = "receive"; break;
            case OTA_END_ERROR:     msg = "end";     break;
        }
        LOG_PRINTF("[OTA] Error %u (%s)\n", (unsigned)error, msg);
    });

    ArduinoOTA.begin();
    LOG_PRINTF("[OTA] Ready - hostname=%s port=3232\n", WIFI_HOSTNAME);
}

static void startWifiManager() {
    WiFi.setHostname(WIFI_HOSTNAME);

    preloadMqttFields();
    _wm.addParameter(&_pMqttServer);
    _wm.addParameter(&_pMqttPort);
    _wm.addParameter(&_pMqttUser);
    _wm.addParameter(&_pMqttPass);
    _wm.addParameter(&_pMqttClient);

    _wm.setSaveParamsCallback(onMqttParamsChanged);
    _wm.setConfigPortalTimeout(300); // 5 min en mode AP avant reboot
    _wm.setConnectTimeout(20);       // 20s max pour rejoindre WiFi connu

    // Bascule AP "intex-spa-setup" si aucun creds OU connexion échoue
    Serial.println("[WiFi] WiFiManager autoConnect...");
    bool ok = _wm.autoConnect("intex-spa-setup");

    persistMqttFieldsIfRequested();

    if (ok) {
        // CRITICAL: désactive le sleep WiFi pour limiter les masquages
        // d'IT GPIO. Combine avec ISR LEVEL3 + tâche pinnée core 1.
        WiFi.setSleep(WIFI_PS_NONE);
        Serial.printf("[WiFi] Connected - IP: %s (sleep=NONE)\n",
                      WiFi.localIP().toString().c_str());
    } else {
        Serial.println("[WiFi] Portal timeout - rebooting");
        delay(1000);
        ESP.restart();
    }
}

void setup() {
    Serial.begin(115200);
    delay(200);
    Serial.println("\n=== Intex Spa ESP32 ===");

#ifdef SPA_DEBUG_CALIBRATION
    Serial.println("[MAIN] Mode CALIBRATION (WiFi+Telnet ON, MQTT+web OFF)");
#else
    Serial.println("[MAIN] Mode PRODUCTION");
#endif

    // WiFi + ConfigStore + Telnet : actifs dans les DEUX modes.
    // MQTT et serveur web : production uniquement.
    ConfigStore::instance().load();
    startWifiManager();
    SpaLog::instance().begin();
    setupOTA();

    SpaProtocol& spa = SpaProtocol::instance();
    spa.begin();
    // Tâche dédiée core 1 : drain les trames hors du loopTask Arduino.
    // → SpaProtocol::loop() ne doit PLUS être appelé depuis loop() ci-dessous.
    SpaProtocol::startTask();

#ifndef SPA_DEBUG_CALIBRATION
    spa.onStateChanged([](const SpaState& s) {
        MqttManager::instance().publishState(s);
        LOG_PRINTF("[SPA] State: pwr=%d flt=%d heat=%d(atteint=%d) bbl=%d eau=%d C consigne=%d%s\n",
                   s.power, s.filter, s.heater, s.heatReached, s.bubble,
                   s.tempActual, s.tempSet, s.tempSetValid ? " C" : " C?");
    });

    MqttManager::instance().begin();
    NetworkManager::instance().begin();
    LOG_PRINTLN("[MAIN] Setup complete - production mode");
#else
    LOG_PRINTLN("[MAIN] Setup complete - calibration mode (telnet OK)");
#endif
}

void loop() {
    if (WiFi.status() != WL_CONNECTED) {
        // WiFiManager s'occupera de reconnecter, mais on laisse une trace.
        static uint32_t lastWarn = 0;
        uint32_t now = millis();
        if (now - lastWarn > 10000) {
            lastWarn = now;
            LOG_PRINTLN("[WiFi] Disconnected");
        }
    }

    ArduinoOTA.handle();
    // NB : SpaProtocol::loop() est désormais piloté par la tâche dédiée
    // sur core 1 (cf. SpaProtocol::startTask). Ne pas l'appeler ici.
    SpaLog::instance().loop();

#ifndef SPA_DEBUG_CALIBRATION
    MqttManager::instance().loop();
    NetworkManager::instance().loop();
#endif
}
