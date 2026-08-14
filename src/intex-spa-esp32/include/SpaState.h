#pragma once
#include <Arduino.h>

// ============================================================
//  SpaState — état courant du spa, partagé entre modules
// ============================================================

struct SpaState {
    // États binaires
    bool power   = false;
    bool filter  = false;
    bool heater  = false;    // chauffe active
    bool heatReached = false; // consigne atteinte
    bool bubble  = false;

    // Températures
    int8_t tempActual  = 0;   // °C affiché
    int8_t tempSetpoint = 0;  // °C consigne

    // Erreur
    char errorCode[8] = {0};

    // Méta
    bool  connected   = false;  // bus spa détecté
    uint32_t lastFrameMs = 0;   // timestamp dernière trame valide

    // Dirty flags pour publication MQTT sélective
    bool dirtyPower    = true;
    bool dirtyFilter   = true;
    bool dirtyHeater   = true;
    bool dirtyBubble   = true;
    bool dirtyTempAct  = true;
    bool dirtyTempSet  = true;
    bool dirtyError    = true;

    void markAllDirty() {
        dirtyPower = dirtyFilter = dirtyHeater = dirtyBubble = true;
        dirtyTempAct = dirtyTempSet = dirtyError = true;
    }

    // Setters avec détection de changement
    void setPower(bool v)         { if (v != power)        { power = v;        dirtyPower   = true; } }
    void setFilter(bool v)        { if (v != filter)       { filter = v;       dirtyFilter  = true; } }
    void setHeater(bool v)        { if (v != heater)       { heater = v;       dirtyHeater  = true; } }
    void setHeatReached(bool v)   { if (v != heatReached)  { heatReached = v;  dirtyHeater  = true; } }
    void setBubble(bool v)        { if (v != bubble)       { bubble = v;       dirtyBubble  = true; } }
    void setTempActual(int8_t v)  { if (v != tempActual)   { tempActual = v;   dirtyTempAct = true; } }
    void setTempSetpoint(int8_t v){ if (v != tempSetpoint) { tempSetpoint = v; dirtyTempSet = true; } }
    void setError(const char* e)  {
        if (strncmp(errorCode, e, sizeof(errorCode)) != 0) {
            strncpy(errorCode, e, sizeof(errorCode)-1);
            dirtyError = true;
        }
    }
};

// Instance globale unique
extern SpaState g_spa;
