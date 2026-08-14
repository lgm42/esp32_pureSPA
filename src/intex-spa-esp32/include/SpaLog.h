#pragma once
#include <Arduino.h>
#include <WiFi.h>

// SpaLog : miroir Serial + diffusion vers clients telnet (port 23).
//
// Usage :
//   SpaLog::instance().begin();   // dans setup() après WiFi connecté
//   SpaLog::instance().loop();    // dans loop()
//
//   LOG_PRINTF("[FOO] x=%d\n", x);   // équivalent Serial.printf + telnet broadcast
//   LOG_PRINTLN("hello");            // équivalent Serial.println + telnet broadcast
//
// Accès distant :
//   telnet intex-spa.local 23
//   (ou IP de l'ESP32)
//
// Limites : pas d'authentification, max SPA_LOG_MAX_CLIENTS clients simultanés.
// À utiliser sur réseau local de confiance uniquement.
class SpaLog {
public:
    static constexpr int    SPA_LOG_MAX_CLIENTS = 3;
    static constexpr size_t SPA_LOG_LINE_BUF    = 256;
    static constexpr int    SPA_LOG_PORT        = 23;

    static SpaLog& instance();

    void begin();
    void loop();

    // Mirror printf/println/print vers Serial et tous les clients telnet.
    void printf(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
    void println(const char* s);
    void print(const char* s);

    // Lecture des entrées clients telnet (pour commandes interactives).
    // Retourne -1 si rien à lire, sinon octet 0..255.
    int  read();
    bool available();

private:
    SpaLog() = default;

    void broadcast(const char* buf, size_t len);
    void acceptNewClients();
    void prune();

    WiFiServer _server{SPA_LOG_PORT};
    WiFiClient _clients[SPA_LOG_MAX_CLIENTS];
    bool       _started = false;
};

#define LOG_PRINTF(...) SpaLog::instance().printf(__VA_ARGS__)
#define LOG_PRINTLN(s)  SpaLog::instance().println(s)
#define LOG_PRINT(s)    SpaLog::instance().print(s)
