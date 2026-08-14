#include "SpaDebug.h"

#ifdef SPA_DEBUG_CALIBRATION

#include "SpaLog.h"
#include "SpaProtocol.h"
#include "freertos/FreeRTOS.h"
#include "soc/gpio_reg.h"
#include "soc/soc.h"
#include <string.h>
#include <stdio.h>

SpaDebug& SpaDebug::instance() {
    static SpaDebug inst;
    return inst;
}

void SpaDebug::begin() {
    _startMs = millis();
    _lastSummaryMs = _startMs;
    resetStats();
    LOG_PRINTLN("");
    LOG_PRINTLN("=== INTEX SPA - SNIFFER PROTOCOL-AWARE ===");
    LOG_PRINTLN("Reference: jnsbyr/esp8266-intexsbh20 (modele SB-H20)");
    LOG_PRINTF ("Inversion DATA: %s (DATA actif-bas cote mainboard)\n",
                _invertData ? "ON" : "OFF");
    LOG_PRINTF ("Validation: %d occurrences / fenetre %d trames\n",
                SPA_DEBUG_VALID_N, SPA_DEBUG_RECENT_WINDOW);
    LOG_PRINTLN("Branchement: CLK=19 LATCH=21 DATA=18");
    LOG_PRINTLN("==========================================");
    printHelp();
}

void SpaDebug::resetStats() {
    _frameTotal   = 0;
    _quietCount   = 0;
    _cueCount     = 0;
    _ledCount     = 0;
    _digitCount   = 0;
    _buttonCount  = 0;
    _unknownCount = 0;
    _rejectCount  = 0;
    _ledKnown     = false;
    _lastLedFrame = 0;
    memset(_displayChars, ' ', sizeof(_displayChars));
    memset(_prevDisplay,  0,   sizeof(_prevDisplay));
    memset(_hist, 0, sizeof(_hist));
    _histCount = 0;
    memset((void*)_recent, 0, sizeof(_recent));
    _recentIdx = 0;
    _lastLedLogMs  = 0;
    _lastDispLogMs = 0;
    _dispDirty     = false;
    _startMs = millis();
    _lastSummaryMs = _startMs;
    SpaProtocol::resetDiag();
    _lastClkEdges = 0;
}

// ── Classification ──────────────────────────────────────────────────
SpaDebug::FrameType SpaDebug::classify(uint16_t f) {
    if (f == 0x0000)            return TYPE_QUIET;
    if (f == CUE_FRAME)         return TYPE_CUE;

    // BUTTON = mot de scan EXACT (CUE 0x0100 | bit bouton). La mainboard
    // les émet à chaque cycle — ce ne sont PAS des appuis. Tout match
    // partiel (ex 0x1BE4) est une trame propre à ce modèle → UNKNOWN,
    // pour qu'elle remonte dans l'histogramme au lieu d'un faux "TEMP_UP".
    switch (f) {
        case CUE_FRAME | BTN_POWER:
        case CUE_FRAME | BTN_FILTER:
        case CUE_FRAME | BTN_HEATER:
        case CUE_FRAME | BTN_BUBBLE:
        case CUE_FRAME | BTN_TEMP_UP:
        case CUE_FRAME | BTN_TEMP_DOWN:
        case CUE_FRAME | BTN_TEMP_UNIT:
            return TYPE_BUTTON;
    }

    // DIGIT strict : exactement UN sélecteur de position (S1/S2/S3/S4)
    // Sinon c'est du bruit ou un type incompatible.
    uint16_t pos = f & DIGIT_MASK;
    if (pos != 0 && (pos & (pos - 1)) == 0) {
        return TYPE_DIGIT;
    }

    if (f & LED_BIT) return TYPE_LED;

    return TYPE_UNKNOWN;
}

// ── 7-seg : extraction de l'octet canonique abcdefg ────────────────
uint8_t SpaDebug::extractSegs(uint16_t f) const {
    uint8_t s = 0;
    if (f & SEG_A) s |= 0x01;
    if (f & SEG_B) s |= 0x02;
    if (f & SEG_C) s |= 0x04;
    if (f & SEG_D) s |= 0x08;
    if (f & SEG_E) s |= 0x10;
    if (f & SEG_F) s |= 0x20;
    if (f & SEG_G) s |= 0x40;
    return s;
}

char SpaDebug::seg7ToChar(uint8_t s) const {
    switch (s & 0x7F) {
        case 0b0111111: return '0'; // abcdef
        case 0b0000110: return '1'; // bc
        case 0b1011011: return '2'; // abdeg
        case 0b1001111: return '3'; // abcdg
        case 0b1100110: return '4'; // bcfg
        case 0b1101101: return '5'; // acdfg
        case 0b1111101: return '6'; // acdefg
        case 0b0000111: return '7'; // abc
        case 0b1111111: return '8'; // abcdefg
        case 0b1101111: return '9'; // abcdfg
        // Glyphes non numériques (unité, erreurs E81/E90..., etc.)
        case 0b0111001: return 'C'; // adef   (0xA58C observe : "C" + DP)
        case 0b1110001: return 'F'; // aefg
        case 0b1111001: return 'E'; // adefg
        case 0b1110110: return 'H'; // bcefg
        case 0b1110011: return 'P'; // abefg
        case 0b1000000: return '-'; // g
        case 0b0000000: return ' '; // blank
        default:        return '?'; // pattern inconnu
    }
}

// ── Handlers de type de trame ──────────────────────────────────────
void SpaDebug::onLedFrame(uint16_t f) {
    _ledCount++;
    bool changed = !_ledKnown || (f != _lastLedFrame);
    if (changed) {
        _lastLedFrame = f;
        _ledKnown = true;
        // Throttle : les LED qui clignotent (STBY) alternent entre 2 trames
        // valides → sans limite ça flood. L'état courant reste visible
        // dans le résumé 5s de toute façon.
        uint32_t now = millis();
        if (now - _lastLedLogMs >= SPA_DEBUG_LED_LOG_MS) {
            _lastLedLogMs = now;
            char desc[96];
            describeLed(f, desc, sizeof(desc));
            LOG_PRINTF("[LED]    0x%04X  %s\n", f, desc);
        }
    }
}

void SpaDebug::onDigitFrame(uint16_t f) {
    _digitCount++;
    // Quelle position ?
    int pos = -1;
    if      (f & S1) pos = 0;
    else if (f & S2) pos = 1;
    else if (f & S3) pos = 2;
    else if (f & S4) pos = 3;
    if (pos < 0) return;

    uint8_t segs = extractSegs(f);
    char c = seg7ToChar(segs);

    // Trame sélecteur-seul sans segments : slot de scan bouton de ce
    // modèle (0x0040, 0x0020, 0x0801...), PAS un digit éteint. Ne pas
    // écraser l'affichage, sinon il "clignote" [038C]/[03 C].
    if (c == ' ') {
        if (_verbose) {
            LOG_PRINTF("[slot%d]  0x%04X\n", pos + 1, f);
        }
        return;
    }

    _displayChars[pos] = c;

    // Diff complet de l'affichage, throttlé : l'afficheur clignote
    // (consigne) → on marque dirty et on logge au plus une fois par
    // SPA_DEBUG_DISP_LOG_MS.
    if (memcmp(_displayChars, _prevDisplay, 4) != 0) {
        bool allSeen = (_displayChars[0] != 0 && _displayChars[1] != 0 &&
                        _displayChars[2] != 0 && _displayChars[3] != 0);
        if (allSeen) _dispDirty = true;
    }
    if (_dispDirty) {
        uint32_t now = millis();
        if (now - _lastDispLogMs >= SPA_DEBUG_DISP_LOG_MS) {
            _lastDispLogMs = now;
            _dispDirty = false;
            memcpy(_prevDisplay, _displayChars, 4);
            LOG_PRINTF("[DISP]   [%c%c%c%c]\n",
                       _displayChars[0], _displayChars[1],
                       _displayChars[2], _displayChars[3]);
        }
    }

    if (_verbose) {
        LOG_PRINTF("[digit%d] 0x%04X  segs=0x%02X  c='%c'\n",
                   pos + 1, f, segs, c);
    }
}

void SpaDebug::onButtonFrame(uint16_t f) {
    // Mots de scan émis par la mainboard à CHAQUE cycle — pas des appuis.
    // On compte, on ne logge qu'en verbose ([SCAN], pas [BTN]).
    _buttonCount++;
    if (_verbose) {
        char desc[64];
        describeButton(f, desc, sizeof(desc));
        LOG_PRINTF("[SCAN]   0x%04X  %s\n", f, desc);
    }
}

void SpaDebug::onUnknownFrame(uint16_t f) {
    // Trame validée (vue N fois) mais hors mapping SB-H20 : candidate
    // canonique de CE modèle. Visible dans l'histogramme du résumé.
    _unknownCount++;
    if (_verbose) {
        LOG_PRINTF("[unk]    0x%04X  ", f);
        printRawBits(f);
        LOG_PRINTLN("");
    }
}

void SpaDebug::recordHist(uint16_t f, uint8_t type) {
    for (int i = 0; i < _histCount; i++) {
        if (_hist[i].frame == f) {
            _hist[i].count++;
            _hist[i].type = type;
            return;
        }
    }
    if (_histCount < HIST_TOPN) {
        _hist[_histCount++] = { f, 1, type };
        return;
    }
    // Remplace l'entrée la moins fréquente
    int minIdx = 0;
    for (int i = 1; i < HIST_TOPN; i++)
        if (_hist[i].count < _hist[minIdx].count) minIdx = i;
    _hist[minIdx] = { f, 1, type };
}

// ── Descriptions humaines ──────────────────────────────────────────
void SpaDebug::describeLed(uint16_t f, char* out, size_t outLen) {
    snprintf(out, outLen,
             "PWR=%d FLT=%d HEAT=%s BUB=%d %s",
             (f & LED_POWER)  ? 1 : 0,
             (f & LED_FILTER) ? 1 : 0,
             (f & LED_HEATER_STBY) ? "STBY" :
             (f & LED_HEATER_ON)   ? "ON"   : "off",
             (f & LED_BUBBLE) ? 1 : 0,
             (f & LED_NO_BEEP) ? "[noBeep]" : "");
}

void SpaDebug::describeButton(uint16_t f, char* out, size_t outLen) {
    const char* name = "?";
    if      (f & BTN_POWER)     name = "POWER";
    else if (f & BTN_HEATER)    name = "HEATER";
    else if (f & BTN_TEMP_UP)   name = "TEMP_UP";
    else if (f & BTN_TEMP_DOWN) name = "TEMP_DOWN";
    else if (f & BTN_TEMP_UNIT) name = "TEMP_UNIT";
    else if (f & BTN_BUBBLE)    name = "BUBBLE";
    else if (f & BTN_FILTER)    name = "FILTER";
    snprintf(out, outLen, "%s", name);
}

// ── Bits raw helper ────────────────────────────────────────────────
void SpaDebug::printRawBits(uint16_t f) {
    char buf[20];
    int p = 0;
    for (int i = 15; i >= 0; i--) {
        buf[p++] = ((f >> i) & 1) ? '1' : '0';
        if (i == 8) buf[p++] = ' ';
    }
    buf[p] = 0;
    LOG_PRINT(buf);
}

// ── Traitement d'une trame ─────────────────────────────────────────
void SpaDebug::processFrame(uint16_t rawFrame) {
    _frameTotal++;
    uint16_t f = _invertData ? (uint16_t)(~rawFrame) : rawFrame;

    // Fenêtre de validation : la valeur doit être apparue >= VALID_N fois
    // dans les RECENT_WINDOW dernières trames (~100 ms). Une corruption
    // à 1 bit est aléatoire → ne se répète pas à l'identique → rejetée.
    int seen = 1; // la trame courante compte
    for (int i = 0; i < SPA_DEBUG_RECENT_WINDOW; i++) {
        if (_recent[i] == f) seen++;
    }
    _recent[_recentIdx++] = f; // wrap naturel uint8_t (fenêtre = 256)

    FrameType t = classify(f);
    if (_snapping) addSnapshot(f, t);

    if (seen < SPA_DEBUG_VALID_N) {
        _rejectCount++;
        return;
    }

    switch (t) {
        case TYPE_QUIET:   _quietCount++; break;
        case TYPE_CUE:     _cueCount++; break;
        case TYPE_DIGIT:   recordHist(f, t); onDigitFrame(f);   break;
        case TYPE_LED:     recordHist(f, t); onLedFrame(f);     break;
        case TYPE_BUTTON:  recordHist(f, t); onButtonFrame(f);  break;
        case TYPE_UNKNOWN: recordHist(f, t); onUnknownFrame(f); break;
    }
}

// ── Tick périodique (commandes + résumé) ───────────────────────────
void SpaDebug::tick() {
    handleInput();

    uint32_t now = millis();
    if (now - _lastSummaryMs >= SPA_DEBUG_SUMMARY_MS) {
        _lastSummaryMs = now;
        printSummary();
    }
}

// ── Résumé périodique ──────────────────────────────────────────────
void SpaDebug::printSummary() {
    uint32_t elapsed = (millis() - _startMs) / 1000;
    if (elapsed == 0) elapsed = 1;

    // Diag bas-niveau ISR
    uint32_t clkNow  = SpaProtocol::clkEdges();
    uint32_t clkDelta = clkNow - _lastClkEdges;
    _lastClkEdges = clkNow;
    uint32_t edgesPerSec = clkDelta / ((SPA_DEBUG_SUMMARY_MS) / 1000);
    int hold = SpaProtocol::readHoldPin();

    LOG_PRINTLN("");
    LOG_PRINTF("[SUM] === t=%lus  total=%lu  QUIET=%lu  CUE=%lu  LED=%lu  DIGIT=%lu  SCAN=%lu  UNK=%lu  rej=%lu  inv=%d v=%d latchLow=%d ===\n",
               (unsigned long)elapsed,
               (unsigned long)_frameTotal,
               (unsigned long)_quietCount,
               (unsigned long)_cueCount,
               (unsigned long)_ledCount,
               (unsigned long)_digitCount,
               (unsigned long)_buttonCount,
               (unsigned long)_unknownCount,
               (unsigned long)_rejectCount,
               _invertData ? 1 : 0,
               _verbose ? 1 : 0,
               SpaProtocol::latchActiveLow() ? 1 : 0);
    LOG_PRINTF("[SUM] ISR:        clkEdges=%lu (%lu/s)  edge=%s  HOLD=%s  overruns=%lu  realign=%lu\n",
               (unsigned long)clkNow,
               (unsigned long)edgesPerSec,
               SpaProtocol::clkPosedge() ? "POS" : "NEG",
               hold ? "HIGH" : "LOW",
               (unsigned long)SpaProtocol::overruns(),
               (unsigned long)SpaProtocol::realigns());
    if (SpaProtocol::injected() > 0) {
        LOG_PRINTF("[SUM] Injection:  pulses emis=%lu  en attente=%s\n",
                   (unsigned long)SpaProtocol::injected(),
                   SpaProtocol::armPending() ? "oui" : "non");
    }

    if (_ledKnown) {
        char desc[96];
        describeLed(_lastLedFrame, desc, sizeof(desc));
        LOG_PRINTF("[SUM] LED state:  0x%04X  %s\n", _lastLedFrame, desc);
    } else {
        LOG_PRINTLN("[SUM] LED state:  (jamais vu)");
    }

    // État décodé par le protocole (celui que verra MQTT/HA)
    {
        SpaState st = SpaProtocol::instance().getState();
        LOG_PRINTF("[SUM] Etat:       PWR=%d FLT=%d HEAT=%d(atteint=%d) BUB=%d  eau=%d%s  consigne=%s%d%s\n",
                   st.power, st.filter, st.heater, st.heatReached, st.bubble,
                   st.tempActual, st.valid ? "C" : "C?",
                   st.tempSetValid ? "" : "(inconnue)",
                   st.tempSet, st.tempSetValid ? "C" : "");
        if (st.error[0]) LOG_PRINTF("[SUM] Erreur:     %s\n", st.error);
    }

    LOG_PRINTF("[SUM] Display:    [%c%c%c%c]\n",
               _displayChars[0] ? _displayChars[0] : ' ',
               _displayChars[1] ? _displayChars[1] : ' ',
               _displayChars[2] ? _displayChars[2] : ' ',
               _displayChars[3] ? _displayChars[3] : ' ');

    if (_histCount > 0) {
        // Copie triée par fréquence décroissante (insertion, <= 20 entrées)
        FrameStat sorted[HIST_TOPN];
        memcpy(sorted, _hist, sizeof(FrameStat) * _histCount);
        for (int i = 1; i < _histCount; i++) {
            FrameStat key = sorted[i];
            int j = i - 1;
            while (j >= 0 && sorted[j].count < key.count) {
                sorted[j + 1] = sorted[j];
                j--;
            }
            sorted[j + 1] = key;
        }
        static const char* clsNames[] = { "QUIET", "CUE", "DIGIT", "LED", "SCAN", "UNK" };
        LOG_PRINTLN("[SUM] Trames canoniques validees (top, triees):");
        for (int i = 0; i < _histCount; i++) {
            const char* cls = (sorted[i].type <= 5) ? clsNames[sorted[i].type] : "?";
            LOG_PRINTF("[SUM]   0x%04X  x%-7lu %s\n",
                       sorted[i].frame, (unsigned long)sorted[i].count, cls);
        }
    }
    LOG_PRINTLN("");
}

// ── Aide ───────────────────────────────────────────────────────────
void SpaDebug::printHelp() {
    LOG_PRINTLN("[HELP] Commandes (Serial ou telnet):");
    LOG_PRINTLN("[HELP]   r  - reset statistiques");
    LOG_PRINTLN("[HELP]   s  - resume immediat");
    LOG_PRINTLN("[HELP]   v  - toggle verbose (log toutes les trames)");
    LOG_PRINTLN("[HELP]   q  - toggle inversion DATA");
    LOG_PRINTLN("[HELP]   l  - toggle polarite LATCH (active-LOW / active-HIGH)");
    LOG_PRINTLN("[HELP]   e  - toggle front CLK (NEGEDGE / POSEDGE), comparer rej=");
    LOG_PRINTLN("[HELP]   f  - TEST PILOTAGE : bascule la FILTRATION (boucle fermee)");
    LOG_PRINTLN("[HELP]  +/- - TEST CONSIGNE : consigne de chauffe +/- 1 C");
    LOG_PRINTLN("[HELP]   c  - capture snapshot 64 trames + intervalles");
    LOG_PRINTLN("[HELP]   d  - dump GPIO brut (8k samples ~16ms) en hex");
    LOG_PRINTLN("[HELP]   h  - cette aide");
    LOG_PRINTLN("[HELP] Notation: [LED]=etat LED (throttle 1s)  [DISP]=affichage (throttle 500ms)");
    LOG_PRINTLN("[HELP]           [SCAN]=mot de scan bouton (verbose only, PAS un appui)");
    LOG_PRINTLN("[HELP]           trames canoniques + inconnues -> histogramme du resume 5s");
    LOG_PRINTLN("");
}

// ── Entree (Serial + telnet) ───────────────────────────────────────
int SpaDebug::readInput() {
    if (Serial.available()) return Serial.read();
    if (SpaLog::instance().available()) return SpaLog::instance().read();
    return -1;
}

void SpaDebug::handleInput() {
    int c;
    while ((c = readInput()) >= 0) {
        switch ((char)c) {
            case 'r':
                resetStats();
                LOG_PRINTLN("[CMD] Stats reinitialisees.");
                break;
            case 's':
                printSummary();
                break;
            case 'v':
                _verbose = !_verbose;
                LOG_PRINTF("[CMD] Verbose = %s\n", _verbose ? "ON" : "OFF");
                break;
            case 'q':
                _invertData = !_invertData;
                LOG_PRINTF("[CMD] Inversion DATA = %s -> reset stats recommande (r)\n",
                           _invertData ? "ON" : "OFF");
                break;
            case 'l':
                SpaProtocol::setLatchActiveLow(!SpaProtocol::latchActiveLow());
                LOG_PRINTF("[CMD] LATCH polarite = active-%s -> reset stats recommande (r)\n",
                           SpaProtocol::latchActiveLow() ? "LOW" : "HIGH");
                break;
            case 'e':
                SpaProtocol::setClkPosedge(!SpaProtocol::clkPosedge());
                LOG_PRINTF("[CMD] CLK edge = %s -> faire 'r' puis comparer rej=\n",
                           SpaProtocol::clkPosedge() ? "POSEDGE" : "NEGEDGE");
                break;
            case 'f': {
                // Test du pilotage en BOUCLE FERMÉE : on demande l'état
                // inverse, le superviseur appuie et vérifie le retour LED.
                bool want = !SpaProtocol::instance().getState().filter;
                SpaProtocol::instance().cmdFilter(want);
                LOG_PRINTF("[CMD] FILTRATION demandee -> %s (le superviseur confirme)\n",
                           want ? "ON" : "OFF");
                break;
            }
            case '+':
            case '-': {
                // Test de la consigne : +/- 1 C par rapport à la consigne
                // connue (ou à la temperature de l'eau si jamais lue).
                SpaState st = SpaProtocol::instance().getState();
                int base   = st.tempSetValid ? st.tempSet : st.tempActual;
                int target = base + ((char)c == '+' ? 1 : -1);
                SpaProtocol::instance().cmdSetTemp(target);
                LOG_PRINTF("[CMD] Consigne demandee -> %d C (base %d, %s)\n",
                           target, base,
                           st.tempSetValid ? "consigne lue" : "consigne inconnue");
                break;
            }
            case 'c':
                startSnapshot();
                break;
            case 'd':
                burstCapture();
                break;
            case 'h':
                printHelp();
                break;
        }
    }
}

// ── Snapshot séquentiel ───────────────────────────────────────────
void SpaDebug::startSnapshot() {
    _snapIdx    = 0;
    _snapLastUs = micros();
    _snapping   = true;
    LOG_PRINTF("[CMD] Snapshot des %d prochaines trames... appuie sur un bouton ou attends\n",
               SNAP_SIZE);
}

void SpaDebug::addSnapshot(uint16_t f, FrameType t) {
    if (_snapIdx >= SNAP_SIZE) return;
    uint32_t now = micros();
    _snap[_snapIdx].frame   = f;
    _snap[_snapIdx].deltaUs = now - _snapLastUs;
    _snap[_snapIdx].type    = t;
    _snapLastUs = now;
    _snapIdx++;
    if (_snapIdx >= SNAP_SIZE) {
        _snapping = false;
        printSnapshot();
    }
}

// ── Burst capture GPIO brut ───────────────────────────────────────
// Échantillonne CLK + LATCH + DATA à haute fréquence, dump en hex
// pour analyse en logic analyzer logiciel (côté PC).
//
// Format: 1 hex char par sample
//   bit 0 = DATA  (gpio 18)
//   bit 1 = LATCH (gpio 21)
//   bit 2 = CLK   (gpio 19)
//   bit 3 = toujours 0
// Sample rate annoncé dans le header de sortie.
void SpaDebug::burstCapture() {
    static uint8_t buf[BURST_SIZE];

    LOG_PRINTF("[BURST] capture %d samples en cours...\n", BURST_SIZE);
    // Petit délai pour que le LOG_PRINTF parte sur telnet avant qu'on bloque
    vTaskDelay(pdMS_TO_TICKS(50));

    // Désactive IT sur ce core uniquement (WiFi sur core 0 continue).
    // Évite tout jitter pendant la capture.
    portDISABLE_INTERRUPTS();

    uint32_t startUs = micros();
    for (int i = 0; i < BURST_SIZE; i++) {
        uint32_t gpio = REG_READ(GPIO_IN_REG);
        uint8_t s = 0;
        if (gpio & (1U << SPA_PIN_DATA)) s |= 0x01;
        if (gpio & (1U << SPA_PIN_HOLD)) s |= 0x02;
        if (gpio & (1U << SPA_PIN_CLK))  s |= 0x04;
        buf[i] = s;
        // Sample rate ~500 kHz (2 µs entre samples).
        // Suffisant pour résoudre du 42 kHz CLK avec >10 samples par bit.
        delayMicroseconds(2);
    }
    uint32_t endUs = micros();

    portENABLE_INTERRUPTS();

    uint32_t durationUs = endUs - startUs;
    uint32_t rateHz = (uint32_t)((uint64_t)BURST_SIZE * 1000000UL / durationUs);

    LOG_PRINTLN("");
    LOG_PRINTF("[BURST_BEGIN] nsamples=%d duration_us=%lu rate_hz=%lu\n",
               BURST_SIZE, (unsigned long)durationUs, (unsigned long)rateHz);
    LOG_PRINTF("[BURST] mapping: bit0=DATA(gpio%d) bit1=LATCH(gpio%d) bit2=CLK(gpio%d)\n",
               SPA_PIN_DATA, SPA_PIN_HOLD, SPA_PIN_CLK);
    LOG_PRINTLN("[BURST] data (1 hex char per sample, 128 chars per line):");

    // Dump 128 chars per line = 64 lines pour 8192 samples
    char line[129];
    static const char hexChars[] = "0123456789ABCDEF";
    for (int i = 0; i < BURST_SIZE; i += 128) {
        int n = 128;
        if (i + n > BURST_SIZE) n = BURST_SIZE - i;
        for (int j = 0; j < n; j++) {
            line[j] = hexChars[buf[i+j] & 0x0F];
        }
        line[n] = 0;
        LOG_PRINTLN(line);
    }
    LOG_PRINTLN("[BURST_END]");
}

void SpaDebug::printSnapshot() {
    LOG_PRINTLN("[SNAP] -- début snapshot --");
    LOG_PRINTLN("[SNAP] idx |  dt(us) | frame  | classe");
    const char* names[] = { "QUIET", "CUE", "DIGIT", "LED", "BTN", "UNK" };
    for (int i = 0; i < SNAP_SIZE; i++) {
        const char* cls = (_snap[i].type >= 0 && _snap[i].type <= 5)
                          ? names[_snap[i].type] : "?";
        LOG_PRINTF("[SNAP] %3d | %7lu | 0x%04X | %s\n",
                   i,
                   (unsigned long)_snap[i].deltaUs,
                   _snap[i].frame,
                   cls);
    }
    LOG_PRINTLN("[SNAP] -- fin snapshot --");
}

#endif // SPA_DEBUG_CALIBRATION
