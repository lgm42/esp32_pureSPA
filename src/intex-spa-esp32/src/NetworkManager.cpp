#include "NetworkManager.h"
#include "ConfigStore.h"
#include "MqttManager.h"
#include "SpaLog.h"
#include "web_site.h"   // généré par le pre-script
#include <ArduinoJson.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <string.h>

NetworkManager& NetworkManager::instance() {
    static NetworkManager inst;
    return inst;
}

// ── begin() ──────────────────────────────────────────────────────────────────
void NetworkManager::begin() {
    setupRoutes();
    _server.begin();
    LOG_PRINTLN("[NET] HTTP server started on port 80");
}

// ── Routes ────────────────────────────────────────────────────────────────────
void NetworkManager::setupRoutes() {
    // API REST
    _server.on("/api/state",       HTTP_GET,  [this]() { handleApiState(); });
    _server.on("/api/command",     HTTP_POST, [this]() { handleApiCommand(); });
    _server.on("/api/config/mqtt", HTTP_GET,  [this]() { handleApiConfigMqttGet(); });
    _server.on("/api/config/mqtt", HTTP_POST, [this]() { handleApiConfigMqttPost(); });
    _server.on("/api/wifi/reset",  HTTP_POST, [this]() { handleApiWifiReset(); });

    // Fichiers statiques depuis web_site.h
    for (int i = 0; i < WEB_SITE_FILE_COUNT; i++) {
        const WebSiteFile& f = WEB_SITE_FILES[i];
        String url = String(f.url);
        _server.on(url.c_str(), HTTP_GET, [this, url]() { serveStatic(url); });
    }

    _server.onNotFound([this]() { handleNotFound(); });
}

// ── Serveur fichiers statiques ────────────────────────────────────────────────
void NetworkManager::serveStatic(const String& url) {
    for (int i = 0; i < WEB_SITE_FILE_COUNT; i++) {
        const WebSiteFile& f = WEB_SITE_FILES[i];
        if (url == f.url) {
            if (f.gzipped) {
                _server.sendHeader("Content-Encoding", "gzip");
            }
            // Cache 1h pour les assets, no-cache pour index
            if (url == "/" || url == "/index.html") {
                _server.sendHeader("Cache-Control", "no-cache");
            } else {
                _server.sendHeader("Cache-Control", "max-age=3600");
            }
            _server.send_P(200, f.contentType,
                           (const char*)f.data, f.length);
            return;
        }
    }
    handleNotFound();
}

// ── GET /api/state ─────────────────────────────────────────────────────────────
void NetworkManager::handleApiState() {
    SpaState s = SpaProtocol::instance().getState();

    JsonDocument doc;
    doc["power"]       = s.power;
    doc["filter"]      = s.filter;
    doc["heater"]      = s.heater;
    doc["bubble"]      = s.bubble;
    doc["heatReached"] = s.heatReached;
    doc["tempActual"]  = s.tempActual;
    doc["tempSet"]     = s.tempSet;
    doc["valid"]       = s.valid;
    doc["error"]       = s.error;

    String out;
    serializeJson(doc, out);
    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", out);
}

// ── POST /api/command ──────────────────────────────────────────────────────────
//  Body JSON : {"cmd":"power","value":"on"}
//              {"cmd":"temp","value":"28"}
void NetworkManager::handleApiCommand() {
    if (!_server.hasArg("plain")) {
        _server.send(400, "application/json", "{\"error\":\"no body\"}");
        return;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, _server.arg("plain"));
    if (err) {
        _server.send(400, "application/json", "{\"error\":\"bad json\"}");
        return;
    }

    const char* cmd = doc["cmd"] | "";
    auto& spa = SpaProtocol::instance();

    if (strcmp(cmd, "power") == 0)
        spa.cmdPower(strcmp(doc["value"] | "", "on") == 0);
    else if (strcmp(cmd, "filter") == 0)
        spa.cmdFilter(strcmp(doc["value"] | "", "on") == 0);
    else if (strcmp(cmd, "heater") == 0)
        spa.cmdHeater(strcmp(doc["value"] | "", "on") == 0);
    else if (strcmp(cmd, "bubble") == 0)
        spa.cmdBubble(strcmp(doc["value"] | "", "on") == 0);
    else if (strcmp(cmd, "temp") == 0)
        spa.cmdSetTemp(atoi(doc["value"] | "20"));
    else {
        _server.send(400, "application/json", "{\"error\":\"unknown cmd\"}");
        return;
    }

    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", "{\"ok\":true}");
}

// ── GET /api/config/mqtt ──────────────────────────────────────────────────────
void NetworkManager::handleApiConfigMqttGet() {
    const MqttConfig& m = ConfigStore::instance().mqtt();

    JsonDocument doc;
    doc["server"]   = m.server;
    doc["port"]     = m.port;
    doc["user"]     = m.user;
    // password volontairement omis (ne jamais renvoyer en clair)
    doc["passwordSet"] = strlen(m.password) > 0;
    doc["clientId"] = m.clientId;

    String out;
    serializeJson(doc, out);
    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", out);
}

// ── POST /api/config/mqtt ─────────────────────────────────────────────────────
//  Body JSON : {"server":"...", "port":1883, "user":"...", "password":"...", "clientId":"..."}
//  password absent ou vide => conserve l'ancien mot de passe.
void NetworkManager::handleApiConfigMqttPost() {
    if (!_server.hasArg("plain")) {
        _server.send(400, "application/json", "{\"error\":\"no body\"}");
        return;
    }

    JsonDocument doc;
    DeserializationError err = deserializeJson(doc, _server.arg("plain"));
    if (err) {
        _server.send(400, "application/json", "{\"error\":\"bad json\"}");
        return;
    }

    MqttConfig cfg = ConfigStore::instance().mqtt();

    if (doc["server"].is<const char*>())
        strlcpy(cfg.server, doc["server"] | "", sizeof(cfg.server));

    if (doc["port"].is<int>()) {
        int p = doc["port"].as<int>();
        if (p > 0 && p <= 65535) cfg.port = (uint16_t) p;
    }

    if (doc["user"].is<const char*>())
        strlcpy(cfg.user, doc["user"] | "", sizeof(cfg.user));

    const char* newPass = doc["password"] | "";
    if (strlen(newPass) > 0)
        strlcpy(cfg.password, newPass, sizeof(cfg.password));

    if (doc["clientId"].is<const char*>()) {
        const char* id = doc["clientId"] | "";
        if (strlen(id) > 0)
            strlcpy(cfg.clientId, id, sizeof(cfg.clientId));
    }

    if (strlen(cfg.server) == 0) {
        _server.send(400, "application/json", "{\"error\":\"server required\"}");
        return;
    }

    ConfigStore::instance().saveMqtt(cfg);
    MqttManager::instance().applyConfig();

    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", "{\"ok\":true}");
}

// ── POST /api/wifi/reset ─────────────────────────────────────────────────────
//  Efface les credentials WiFi stockés par WiFiManager et redémarre.
void NetworkManager::handleApiWifiReset() {
    _server.sendHeader("Access-Control-Allow-Origin", "*");
    _server.send(200, "application/json", "{\"ok\":true,\"msg\":\"rebooting\"}");
    delay(500);
    WiFiManager wm;
    wm.resetSettings();
    delay(500);
    ESP.restart();
}

// ── 404 ───────────────────────────────────────────────────────────────────────
void NetworkManager::handleNotFound() {
    _server.send(404, "text/plain", "Not found");
}

// ── loop() ───────────────────────────────────────────────────────────────────
void NetworkManager::loop() {
    _server.handleClient();
}
