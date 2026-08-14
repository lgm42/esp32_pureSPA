#pragma once
#include "Config.h"

#ifdef SPA_DEBUG_CALIBRATION
#include <Arduino.h>

// ============================================================
//  SpaDebug — sniffer protocol-aware (jnsbyr SB-H20 ref)
//
//  Classe chaque trame 16 bits en :
//    CUE      — trame de synchronisation (silencieuse)
//    LED      — état des LEDs (log si state change)
//    DIGIT    — un des 4 digits 7-seg (assemble l'affichage)
//    BUTTON   — appui bouton (log immédiat)
//    UNKNOWN  — trame non classifiable (histogramme top 8)
//
//  Sortie : Serial USB + telnet (port 23).
//
//  Toggles interactifs (Serial ou telnet) :
//    q  → inverse les bits DATA (réf. jnsbyr applique !digitalRead).
//         Activé par défaut. Désactiver si ton câblage n'inverse pas.
//    v  → verbeux : log toutes les trames classifiées (par défaut OFF).
//    r  → reset stats
//    s  → résumé immédiat
//    b  → bits de la dernière trame brute
//    h  → aide
// ============================================================

class SpaDebug {
public:
    static SpaDebug& instance();

    void begin();
    // Traite UNE trame dépilée du ring buffer (appelé en rafale par
    // SpaProtocol::loop). tick() gère les commandes + résumé périodique.
    void processFrame(uint16_t rawFrame);
    void tick();

private:
    SpaDebug() = default;

    // ── Constantes du protocole (vue POST-inversion, format jnsbyr) ──
    static constexpr uint16_t CUE_FRAME = 0x0100; // match exact
    static constexpr uint16_t LED_BIT   = 0x4000;

    // Sélecteurs de position de digit (mask = bit du digit dans la trame)
    static constexpr uint16_t S1 = 0x0040;
    static constexpr uint16_t S2 = 0x0020;
    static constexpr uint16_t S3 = 0x0800;
    static constexpr uint16_t S4 = 0x0004;
    static constexpr uint16_t DIGIT_MASK = S1 | S2 | S3 | S4;

    // Bits segment dans une trame DIGIT
    static constexpr uint16_t SEG_A  = 0x2000;
    static constexpr uint16_t SEG_B  = 0x1000;
    static constexpr uint16_t SEG_C  = 0x0200;
    static constexpr uint16_t SEG_D  = 0x0400;
    static constexpr uint16_t SEG_E  = 0x0080;
    static constexpr uint16_t SEG_F  = 0x0008;
    static constexpr uint16_t SEG_G  = 0x0010;
    static constexpr uint16_t SEG_DP = 0x8000;

    // Bits LED dans une trame LED
    static constexpr uint16_t LED_POWER        = 0x0001;
    static constexpr uint16_t LED_FILTER       = 0x1000;
    static constexpr uint16_t LED_HEATER_ON    = 0x0080;
    static constexpr uint16_t LED_HEATER_STBY  = 0x0200;
    static constexpr uint16_t LED_BUBBLE       = 0x0400;
    static constexpr uint16_t LED_NO_BEEP      = 0x0100;

    // Codes boutons
    static constexpr uint16_t BTN_POWER     = 0x0400;
    static constexpr uint16_t BTN_FILTER    = 0x0002;
    static constexpr uint16_t BTN_HEATER    = 0x8000;
    static constexpr uint16_t BTN_BUBBLE    = 0x0008;
    static constexpr uint16_t BTN_TEMP_UP   = 0x1000;
    static constexpr uint16_t BTN_TEMP_DOWN = 0x0080;
    static constexpr uint16_t BTN_TEMP_UNIT = 0x2000;
    static constexpr uint16_t BUTTON_MASK   =
        BTN_POWER | BTN_FILTER | BTN_HEATER | BTN_BUBBLE |
        BTN_TEMP_UP | BTN_TEMP_DOWN | BTN_TEMP_UNIT;

    enum FrameType { TYPE_QUIET, TYPE_CUE, TYPE_DIGIT, TYPE_LED, TYPE_BUTTON, TYPE_UNKNOWN };

    FrameType classify(uint16_t f);

    void onLedFrame(uint16_t f);
    void onDigitFrame(uint16_t f);
    void onButtonFrame(uint16_t f);
    void onUnknownFrame(uint16_t f);

    void printSummary();
    void printHelp();
    void printRawBits(uint16_t f);
    void describeButton(uint16_t f, char* out, size_t outLen);
    void describeLed(uint16_t f, char* out, size_t outLen);

    // I/O
    void handleInput();
    int  readInput();

    // 7-seg
    uint8_t extractSegs(uint16_t f) const;
    char    seg7ToChar(uint8_t segs) const;

    // ── State (toggles) ────────────────────────────────────────────
    // inv=true : la mainboard pilote DATA en actif-bas (confirmé : avec
    // inversion les 7 mots de scan boutons matchent jnsbyr au bit près,
    // CUE=0x0100 présent, digits décodés). Le level-shifter non-inverseur
    // n'y change rien : l'inversion est logique, pas électrique.
    bool _invertData = true;
    bool _verbose    = false;

    // ── Stats ──────────────────────────────────────────────────────
    uint32_t _startMs       = 0;
    uint32_t _lastSummaryMs = 0;
    uint32_t _frameTotal    = 0;
    uint32_t _quietCount    = 0;
    uint32_t _cueCount      = 0;
    uint32_t _ledCount      = 0;
    uint32_t _digitCount    = 0;
    uint32_t _buttonCount   = 0;
    uint32_t _unknownCount  = 0;
    uint32_t _rejectCount   = 0; // trames rejetées par la fenêtre de validation
    uint32_t _lastClkEdges  = 0; // pour calculer le rate

    // ── Fenêtre de validation anti-bruit ──────────────────────────
    // Une trame n'est traitée que si sa valeur exacte apparaît
    // >= SPA_DEBUG_VALID_N fois dans les SPA_DEBUG_RECENT_WINDOW
    // dernières trames brutes. Index uint8_t : wrap naturel à 256.
    uint16_t _recent[SPA_DEBUG_RECENT_WINDOW];
    uint8_t  _recentIdx = 0;

    // ── Throttle logs ─────────────────────────────────────────────
    uint32_t _lastLedLogMs  = 0;
    uint32_t _lastDispLogMs = 0;
    bool     _dispDirty     = false;

    // ── Decoded LED state ──────────────────────────────────────────
    uint16_t _lastLedFrame  = 0;
    bool     _ledKnown      = false;

    // ── Decoded display (4 digits) ─────────────────────────────────
    // _displayChars[0..3] : caractère affichable (' ', '0'..'9', 'E', '?')
    char     _displayChars[4] = {' ', ' ', ' ', ' '};
    char     _prevDisplay[4]  = {0, 0, 0, 0};

    // ── Histogramme des trames VALIDÉES (toutes classes) ───────────
    // C'est l'outil de rétro-ingénierie principal : liste des trames
    // canoniques du panneau avec leur classe et leur fréquence,
    // affichée triée dans le résumé. Remplace le flood par-trame.
    struct FrameStat { uint16_t frame; uint32_t count; uint8_t type; };
    static constexpr int HIST_TOPN = 20;
    FrameStat _hist[HIST_TOPN];
    int       _histCount = 0;
    void      recordHist(uint16_t f, uint8_t type);

    void resetStats();

    // ── Snapshot séquentiel (commande 'c') ─────────────────────────
    // Capture les N prochaines trames avec leur intervalle temporel,
    // puis dump le tableau. Outil de rétro-ingénierie protocole.
    static constexpr int SNAP_SIZE = 64;
    struct SnapEntry { uint16_t frame; uint32_t deltaUs; FrameType type; };
    SnapEntry _snap[SNAP_SIZE];
    int       _snapIdx       = 0;
    bool      _snapping      = false;
    uint32_t  _snapLastUs    = 0;
    void      startSnapshot();
    void      addSnapshot(uint16_t f, FrameType t);
    void      printSnapshot();

    // ── Burst capture GPIO brut (commande 'd') ────────────────────
    // Échantillonne CLK + LATCH + DATA à haute fréquence pendant
    // quelques ms, dump en hex pour analyse externe (logic analyzer
    // logiciel). Sample rate ~500 kHz, 8192 samples = ~16 ms.
    static constexpr int BURST_SIZE = 8192;
    void burstCapture();
};

#endif // SPA_DEBUG_CALIBRATION
