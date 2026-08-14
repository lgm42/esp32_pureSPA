#pragma once
#include <Arduino.h>
#include <functional>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "Config.h"

struct SpaState {
    bool power        = false;
    bool filter       = false;
    bool heater       = false;
    bool bubble       = false;
    bool heatReached  = false;
    int  tempActual   = 0;
    int  tempSet      = 0;
    bool valid        = false;  // tempActual connue
    bool tempSetValid = false;  // consigne déjà observée au moins une fois
    char error[32]    = "";
};

class SpaProtocol {
public:
    static SpaProtocol& instance();

    void begin();
    void loop();

    // Démarre une tâche FreeRTOS dédiée sur core 1 (l'autre core que WiFi).
    // À appeler depuis setup() après begin().
    static void startTask();

    SpaState getState() const;

    void cmdPower(bool on);
    void cmdFilter(bool on);
    void cmdHeater(bool on);
    void cmdBubble(bool on);
    void cmdSetTemp(int targetCelsius);

    using StateChangedCb = std::function<void(const SpaState&)>;
    void onStateChanged(StateChangedCb cb) { _onStateChanged = cb; }

private:
    SpaProtocol() = default;

    // ISR unique sur CLK (montée). LATCH est lu inline comme gate
    // ET comme signal de reset (pas d'ISR LATCH séparée).
    // Installée via gpio_install_isr_service à un niveau IT élevé pour
    // préempter le WiFi (qui sinon vole des cycles ISR sur ESP32).
    static void IRAM_ATTR isrClock(void* arg);
    static void IRAM_ATTR isrLatchEdge(void* arg); // legacy, vide

    // Tâche FreeRTOS pinnée sur core 1, réveillée par notif depuis l'ISR.
    static void taskFunc(void* arg);
    static TaskHandle_t _taskHandle;

    // Afficheur multiplexé : une trame = un digit (sélecteur + segments)
    static uint8_t extractSegs(uint16_t frame);
    static char    seg7ToChar(uint8_t segs);
    void           applyDigitFrame(uint16_t frame);
    char           _disp[4] = { ' ', ' ', ' ', ' ' };

    // ── Superviseur de pilotage (boucle fermée) ──────────────────────
    // Un bouton étant un toggle, on mémorise l'état VOULU et on rappuie
    // tant que l'état LU ne correspond pas, en respectant un délai
    // minimum entre deux appuis. Abandon + trace après N essais.
    enum Want : int8_t { WANT_NONE = -1, WANT_OFF = 0, WANT_ON = 1 };
    struct Target {
        int8_t  want  = WANT_NONE;
        uint8_t tries = 0;
    };
    Target _tPower, _tFilter, _tHeater, _tBubble;

    void supervise();
    bool applyTarget(Target& t, bool actual, uint16_t scanWord, const char* name);
    void stepTemp();
    void markCommandSent();

    uint32_t _lastCmdMs  = 0;
    int      _targetTemp = -1;
    uint8_t  _tempTries  = 0;

    // ── Lecture de la consigne ───────────────────────────────────────
    // Valeur brute actuellement affichée, avant tout arbitrage
    // consigne / température de l'eau.
    int  _dispValue = -1;

    // Un appui +/- est en cours et on attend d'en lire le résultat.
    // Règle d'acceptation : la valeur lue doit DIFFÉRER de celle
    // affichée à l'instant de l'appui. Un appui change forcément la
    // consigne ; une valeur inchangée prouve qu'on lit encore la
    // température de l'eau.
    bool     _awaitSetpoint   = false;
    uint32_t _pressMs         = 0;
    int      _dispBeforePress = -1;

    // Dernier bip entendu (bit noBeep effacé dans une trame LED). Signale
    // un appui bouton QUEL QU'EN SOIT L'AUTEUR — c'est le seul moyen de
    // savoir que l'utilisateur a touché le panneau.
    uint32_t _lastBeepMs = 0;
    bool     _beepSeen   = false;
    bool     displaySuspect() const;

    // ── Sonde de consigne au démarrage ───────────────────────────────
    // Home Assistant envoie une consigne numérique : il faut connaître
    // la valeur courante du spa avant de pouvoir converger. On ne peut
    // pas savoir si le premier appui révèle la consigne ou l'incrémente
    // aussi (l'afficheur donne le même résultat). D'où une séquence
    // NEUTRE dans les deux cas : "+", attente du retour de l'afficheur
    // à la température de l'eau, puis "-". La valeur lue au second appui
    // est la consigne, et le spa est laissé dans l'état trouvé.
    uint8_t  _probeStep     = 0;
    bool     _probeDone     = false;
    uint8_t  _probeTries    = 0;
    uint32_t _probeRevertMs = 0;
    void     probeSetpoint();
    void     beginSetpointRead();   // arme la lecture qui suit un appui

    static volatile uint16_t _shiftReg;
    static volatile uint8_t  _bitCount;

    // Ring buffer ISR -> tâche (SPA_RING_SIZE = 256, wrap naturel uint8_t).
    // Remplace l'ancienne mailbox 1 case (_lastFrame/_frameReady) qui
    // perdait ~90% des trames (overruns).
    static volatile uint16_t _ring[SPA_RING_SIZE];
    static volatile uint8_t  _ringHead;   // écrit par l'ISR uniquement
    static volatile uint8_t  _ringTail;   // écrit par le consommateur uniquement

    // Diagnostics (lus depuis SpaDebug)
    static volatile uint32_t _clkEdges;     // toute IT CLK (gated ou non)
    static volatile uint32_t _overruns;     // frames perdues car ring plein
    static volatile uint32_t _realigns;     // bits partiels jetés au front LATCH (= slips corrigés)
    static volatile bool     _latchActiveLow; // toggle polarité LATCH
    static volatile bool     _clkPosedge;     // front CLK échantillonné

    // Injection bouton (lus/écrits par l'ISR)
    static volatile uint16_t _armedRaw;     // mot de scan attendu, espace BRUT
    static volatile uint32_t _armedCount;   // pulses restants à injecter
    static volatile uint32_t _injected;     // pulses réellement émis

    // Décodage production d'une trame dépilée du ring
    void handleFrame(uint16_t frame);

public:
    // Accès diagnostic depuis SpaDebug (calibration)
    static uint32_t clkEdges()              { return _clkEdges; }
    static uint32_t overruns()              { return _overruns; }
    static uint32_t realigns()              { return _realigns; }
    static bool     latchActiveLow()        { return _latchActiveLow; }
    static void     setLatchActiveLow(bool v) { _latchActiveLow = v; }
    static int      readHoldPin()           { return digitalRead(SPA_PIN_HOLD); }
    static void     resetDiag()             { _clkEdges = 0; _overruns = 0; _realigns = 0; }

    // Dépile une trame du ring buffer. false si vide.
    static bool popFrame(uint16_t& f);

    // ── Injection d'appui bouton ─────────────────────────────────────
    // Arme l'ISR : à chaque fois qu'elle verra passer le mot de scan
    // `canonicalWord`, elle tirera DATA bas pendant SPA_BTN_PULSE_US.
    // L'injection DOIT se faire dans l'ISR : quand la tâche dépile la
    // trame du ring, la fenêtre de scan est passée depuis longtemps.
    // `pulses` ≈ durée d'appui (le mot revient à ~40 Hz, donc 8 pulses
    // ≈ 200 ms d'appui).
    static void     armButton(uint16_t canonicalWord, uint32_t pulses = 8);
    static bool     armPending()  { return _armedCount > 0; }
    static uint32_t injected()    { return _injected; }

    // Front d'échantillonnage CLK à chaud (A/B test via commande 'e' :
    // comparer le taux de rejet rej= du résumé sur chaque front).
    static void setClkPosedge(bool posedge);
    static bool clkPosedge() { return _clkPosedge; }

private:

    SpaState _state;
    SpaState _prevState;
    // Fenêtre anti-bruit : une trame n'est appliquée que si sa valeur
    // exacte est apparue >= SPA_FRAME_VALID_COUNT fois dans les N
    // dernières. Un flux multiplexé n'envoie JAMAIS deux trames
    // identiques de suite (CUE/digit1/digit2/LED/scan alternent) : un
    // simple compteur de répétitions consécutives ne déclencherait
    // jamais.
    static const int RECENT_N = 64;
    uint16_t _recent[RECENT_N] = {0};
    uint8_t  _recentIdx        = 0;
    bool     acceptFrame(uint16_t canonical);

    // Stats pour log distant (production)
    uint32_t _frameRxCount  = 0;
    uint32_t _lastDumpMs    = 0;
    uint16_t _lastRawSeen   = 0;

    StateChangedCb _onStateChanged;
};
