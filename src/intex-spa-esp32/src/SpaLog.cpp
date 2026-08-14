#include "SpaLog.h"
#include <stdarg.h>

SpaLog& SpaLog::instance() {
    static SpaLog inst;
    return inst;
}

void SpaLog::begin() {
    if (_started) return;
    _server.begin();
    _server.setNoDelay(true);
    _started = true;
    Serial.printf("[LOG] Telnet server on port %d\n", SPA_LOG_PORT);
}

void SpaLog::acceptNewClients() {
    if (!_server.hasClient()) return;

    WiFiClient newClient = _server.accept();
    for (int i = 0; i < SPA_LOG_MAX_CLIENTS; i++) {
        if (!_clients[i] || !_clients[i].connected()) {
            if (_clients[i]) _clients[i].stop();
            _clients[i] = newClient;
            _clients[i].setNoDelay(true);
            _clients[i].printf("=== Intex Spa ESP32 — telnet log connected (slot %d) ===\r\n", i);
            return;
        }
    }
    // Slots pleins → refus poli
    newClient.println("Too many clients, try later.");
    newClient.stop();
}

void SpaLog::prune() {
    for (int i = 0; i < SPA_LOG_MAX_CLIENTS; i++) {
        if (_clients[i] && !_clients[i].connected()) {
            _clients[i].stop();
        }
    }
}

void SpaLog::loop() {
    if (!_started) return;
    acceptNewClients();
    prune();
    // Les entrées clients sont consommées via read()/available() par
    // l'utilisateur (ex: SpaDebug pour les commandes interactives).
}

bool SpaLog::available() {
    if (!_started) return false;
    for (int i = 0; i < SPA_LOG_MAX_CLIENTS; i++) {
        if (_clients[i] && _clients[i].connected() && _clients[i].available()) {
            return true;
        }
    }
    return false;
}

int SpaLog::read() {
    if (!_started) return -1;
    for (int i = 0; i < SPA_LOG_MAX_CLIENTS; i++) {
        if (_clients[i] && _clients[i].connected() && _clients[i].available()) {
            return _clients[i].read();
        }
    }
    return -1;
}

void SpaLog::broadcast(const char* buf, size_t len) {
    Serial.write((const uint8_t*)buf, len);
    if (!_started) return;
    for (int i = 0; i < SPA_LOG_MAX_CLIENTS; i++) {
        if (_clients[i] && _clients[i].connected()) {
            _clients[i].write((const uint8_t*)buf, len);
        }
    }
}

void SpaLog::printf(const char* fmt, ...) {
    char buf[SPA_LOG_LINE_BUF];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if ((size_t)n >= sizeof(buf)) n = sizeof(buf) - 1;
    broadcast(buf, (size_t)n);
}

void SpaLog::println(const char* s) {
    size_t l = strlen(s);
    broadcast(s, l);
    broadcast("\r\n", 2);
}

void SpaLog::print(const char* s) {
    broadcast(s, strlen(s));
}
