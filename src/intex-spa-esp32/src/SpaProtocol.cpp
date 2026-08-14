#include "SpaProtocol.h"
#include "SpaDebug.h"
#include "SpaLog.h"   // le superviseur trace dans les deux modes
#include <string.h>
#include "driver/gpio.h"
#include "esp_intr_alloc.h"
#include "soc/gpio_reg.h"
#include "esp_rom_sys.h"   // esp_rom_delay_us : sûr en IRAM

// ── Variables statiques ISR (IRAM) ───────────────────────────────────────────
volatile uint16_t SpaProtocol::_shiftReg       = 0;
volatile uint8_t  SpaProtocol::_bitCount       = 0;
volatile uint16_t SpaProtocol::_ring[SPA_RING_SIZE] = {0};
volatile uint8_t  SpaProtocol::_ringHead       = 0;
volatile uint8_t  SpaProtocol::_ringTail       = 0;
volatile uint32_t SpaProtocol::_clkEdges       = 0;
volatile uint32_t SpaProtocol::_overruns       = 0;
volatile uint32_t SpaProtocol::_realigns       = 0;
volatile bool     SpaProtocol::_latchActiveLow = true;
volatile bool     SpaProtocol::_clkPosedge     = true;  // confirme : POSEDGE
volatile uint16_t SpaProtocol::_armedRaw       = 0;
volatile uint32_t SpaProtocol::_armedCount     = 0;
volatile uint32_t SpaProtocol::_injected       = 0;
TaskHandle_t      SpaProtocol::_taskHandle     = nullptr;

// ── Singleton ────────────────────────────────────────────────────────────────
SpaProtocol& SpaProtocol::instance() {
    static SpaProtocol inst;
    return inst;
}

// ── begin() ──────────────────────────────────────────────────────────────────
void SpaProtocol::begin() {
    // Config GPIO via API ESP-IDF (plus précis que pinMode pour les flags ISR)
    gpio_config_t cfg = {};
    cfg.pin_bit_mask = (1ULL << SPA_PIN_CLK) | (1ULL << SPA_PIN_HOLD);
    cfg.mode         = GPIO_MODE_INPUT;
    cfg.pull_up_en   = GPIO_PULLUP_DISABLE;
    cfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    // Front MONTANT : confirmé expérimentalement (A/B via commande 'e').
    // POSEDGE -> rej=0.5%, UNK=0, affichage stable.
    // NEGEDGE -> rej=32%, flux qui glisse d'un bit en permanence.
    cfg.intr_type    = GPIO_INTR_POSEDGE;
    gpio_config(&cfg);

    gpio_config_t dataCfg = {};
    dataCfg.pin_bit_mask = (1ULL << SPA_PIN_DATA);
    dataCfg.mode         = GPIO_MODE_INPUT;
    dataCfg.pull_up_en   = GPIO_PULLUP_ENABLE;
    dataCfg.pull_down_en = GPIO_PULLDOWN_DISABLE;
    dataCfg.intr_type    = GPIO_INTR_DISABLE;
    gpio_config(&dataCfg);

    // IT sur HOLD/LATCH (les deux fronts) : le front "retour idle" est
    // l'autorité de cadrage des trames (cf. isrLatchEdge). Sans lui, le
    // cadrage repose sur le comptage 16 bits seul : un edge CLK raté
    // décale TOUTES les trames suivantes d'un bit, durablement (observé :
    // trames digits <<1/<<2 canoniques dans l'histogramme).
    gpio_set_intr_type((gpio_num_t)SPA_PIN_HOLD, GPIO_INTR_ANYEDGE);

    // ISR à HAUT NIVEAU (LEVEL3 + IRAM) pour préempter le WiFi (LEVEL1).
    // Sans ça, le WiFi peut masquer notre IT pendant plusieurs ms.
    static bool isrServiceInstalled = false;
    if (!isrServiceInstalled) {
        esp_err_t err = gpio_install_isr_service(
            ESP_INTR_FLAG_LEVEL3 | ESP_INTR_FLAG_IRAM);
        if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
            isrServiceInstalled = true;
        }
    }
    gpio_isr_handler_add((gpio_num_t)SPA_PIN_CLK,  isrClock,     nullptr);
    gpio_isr_handler_add((gpio_num_t)SPA_PIN_HOLD, isrLatchEdge, nullptr);

#ifdef SPA_DEBUG_CALIBRATION
    SpaDebug::instance().begin();
#else
    LOG_PRINTLN("[SPA] Protocol started");
#endif
}

// ── ISR CLK : gate LATCH actif-bas + accumulation 16 bits ─────────────────────
//
// LATCH est HIGH entre les trames et LOW pendant la transmission des 16 bits.
// On ne compte les bits que pendant LATCH=LOW. L'OR avec (BITS-1) garantit
// la capture du 16e bit si LATCH remonte juste avant son edge (robustesse
// timing — reprise exacte de la logique jnsbyr).
// ISR CLK : gate LATCH inline, lecture GPIO directe par registre.
// Pas de fallback BITS-1 : sur ce modèle, le spa relâche DATA en HIGH
// juste avant la remontée LATCH, et le fallback capturait ce "trailing
// release" comme un bit utile → générait du 0x0001 parasite à ~160/s.
// Sans fallback, on perd marginalement quelques trames si LATCH remonte
// très tôt, mais on supprime tout le bruit d'alignement.
void IRAM_ATTR SpaProtocol::isrClock(void* /*arg*/) {
    _clkEdges++;
    // Lecture registre direct au lieu de digitalRead (économie ~1-2 µs/bit)
    uint32_t gpio = REG_READ(GPIO_IN_REG);
    int hold = (gpio >> SPA_PIN_HOLD) & 1;
    bool enabled = _latchActiveLow ? (hold == 0) : (hold == 1);

    if (enabled) {
        int data = (gpio >> SPA_PIN_DATA) & 1;
        _shiftReg = (_shiftReg << 1) | data;
        _bitCount++;
        if (_bitCount == SPA_FRAME_BITS) {
            // ── Injection d'appui bouton ──────────────────────────────
            // La trame de scan vient de se terminer : c'est MAINTENANT
            // (et seulement maintenant) qu'un vrai clavier tirerait DATA
            // bas. Registres directs : digitalWrite n'est pas IRAM-safe.
            if (_armedCount > 0 && _shiftReg == _armedRaw) {
                const uint32_t mask = 1u << SPA_PIN_DATA;
                esp_rom_delay_us(SPA_BTN_DELAY_US);
                REG_WRITE(GPIO_OUT_W1TC_REG,     mask); // niveau bas d'abord
                REG_WRITE(GPIO_ENABLE_W1TS_REG,  mask); // puis passage en sortie
                esp_rom_delay_us(SPA_BTN_PULSE_US);
                REG_WRITE(GPIO_ENABLE_W1TC_REG,  mask); // relâche (retour entrée)
                _armedCount--;
                _injected++;
            }

            // Push dans le ring (wrap naturel uint8_t, taille 256).
            uint8_t next = (uint8_t)(_ringHead + 1);
            if (next == _ringTail) {
                _overruns++;            // ring plein : trame perdue
            } else {
                _ring[_ringHead] = _shiftReg;
                _ringHead = next;
            }
            // Auto-reset après latch : permet de capturer plusieurs trames
            // successives si LATCH reste actif > 16 CLK (cas normal du
            // protocole spa : plusieurs trames par fenêtre).
            _bitCount = 0;
            _shiftReg = 0;

            // Réveille la tâche dédiée core 1 (event-driven, pas de polling)
            if (_taskHandle) {
                BaseType_t woken = pdFALSE;
                vTaskNotifyGiveFromISR(_taskHandle, &woken);
                if (woken) portYIELD_FROM_ISR();
            }
        }
    } else {
        // LATCH idle : reset état pour aligner proprement la prochaine
        // fenêtre LATCH=actif. Évite que les bits d'une fenêtre se
        // mélangent avec ceux d'une autre.
        _bitCount = 0;
        _shiftReg = 0;
    }
}

// ISR LATCH (les deux fronts) : autorité de cadrage. Quand LATCH repasse
// idle, la trame doit faire exactement 16 bits ; un reliquat partiel est
// un slip d'alignement (edge CLK raté) → jeté + compté dans _realigns.
// Le prochain slip ne contamine ainsi qu'une seule trame au lieu de
// décaler tout le flux jusqu'au prochain idle.
void IRAM_ATTR SpaProtocol::isrLatchEdge(void* /*arg*/) {
    uint32_t gpio = REG_READ(GPIO_IN_REG);
    int hold = (gpio >> SPA_PIN_HOLD) & 1;
    bool idle = _latchActiveLow ? (hold == 1) : (hold == 0);
    if (!idle) return; // front d'entrée en fenêtre : rien à faire

    if (_bitCount != 0) {
        // Bits partiels accumulés (le cas == 16 est déjà émis par isrClock
        // qui remet _bitCount à 0) : slip d'alignement, on jette.
        _realigns++;
        _bitCount = 0;
        _shiftReg = 0;
    }
}

void SpaProtocol::armButton(uint16_t canonicalWord, uint32_t pulses) {
    _armedRaw   = (uint16_t)~canonicalWord;  // l'ISR travaille en brut
    _armedCount = pulses;
}

void SpaProtocol::setClkPosedge(bool posedge) {
    _clkPosedge = posedge;
    gpio_set_intr_type((gpio_num_t)SPA_PIN_CLK,
                       posedge ? GPIO_INTR_POSEDGE : GPIO_INTR_NEGEDGE);
    // Repartir propre : la trame en cours d'accumulation est invalide
    _bitCount = 0;
    _shiftReg = 0;
}

bool SpaProtocol::popFrame(uint16_t& f) {
    if (_ringTail == _ringHead) return false;
    f = _ring[_ringTail];
    _ringTail = (uint8_t)(_ringTail + 1);
    return true;
}

// Tâche FreeRTOS pinnée sur core 1, priorité 5 (au-dessus du loopTask
// Arduino qui est à 1). Bloque sur notification depuis l'ISR : pas de
// polling, pas de gaspillage CPU. Le timeout 50ms garantit qu'on ne reste
// pas figé si l'ISR ne fire plus (pour traiter les résumés périodiques).
void SpaProtocol::taskFunc(void* /*arg*/) {
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(50));
        instance().loop();
    }
}

void SpaProtocol::startTask() {
    if (_taskHandle) return;
    xTaskCreatePinnedToCore(
        taskFunc,
        "spaProtocolTask",
        4096,        // stack
        nullptr,     // arg
        5,           // priorité (loopTask Arduino = 1, WiFi ~19 sur core 0)
        &_taskHandle,
        1            // core 1 (core 0 = WiFi)
    );
}

// ── Décodage 7 segments ───────────────────────────────────────────────────────
//  Ramène les bits segment épars de la trame vers l'octet canonique
//  abcdefg (bit0=a ... bit6=g).
uint8_t SpaProtocol::extractSegs(uint16_t f) {
    uint8_t s = 0;
    if (f & SPA_SEG_A) s |= 0x01;
    if (f & SPA_SEG_B) s |= 0x02;
    if (f & SPA_SEG_C) s |= 0x04;
    if (f & SPA_SEG_D) s |= 0x08;
    if (f & SPA_SEG_E) s |= 0x10;
    if (f & SPA_SEG_F) s |= 0x20;
    if (f & SPA_SEG_G) s |= 0x40;
    return s;
}

char SpaProtocol::seg7ToChar(uint8_t s) {
    switch (s & 0x7F) {
        case 0b0111111: return '0';
        case 0b0000110: return '1';
        case 0b1011011: return '2';
        case 0b1001111: return '3';
        case 0b1100110: return '4';
        case 0b1101101: return '5';
        case 0b1111101: return '6';
        case 0b0000111: return '7';
        case 0b1111111: return '8';
        case 0b1101111: return '9';
        case 0b0111001: return 'C';
        case 0b1110001: return 'F';
        case 0b1111001: return 'E';
        case 0b1110110: return 'H';
        case 0b1110011: return 'P';
        case 0b1000000: return '-';
        case 0b0000000: return ' ';
        default:        return '?';
    }
}

// Applique une trame digit à l'afficheur mémorisé, puis reconstruit la
// température quand les 3 premières positions sont des chiffres.
// L'afficheur montre « 038C » : 3 chiffres + l'unité en position 4.
void SpaProtocol::applyDigitFrame(uint16_t f) {
    uint16_t sel = f & SPA_SEL_MASK;
    if (sel == 0 || (sel & (sel - 1)) != 0) return; // pas exactement 1 sélecteur

    int pos;
    if      (sel & SPA_SEL_DIGIT1) pos = 0;
    else if (sel & SPA_SEL_DIGIT2) pos = 1;
    else if (sel & SPA_SEL_DIGIT3) pos = 2;
    else                           pos = 3;

    char c = seg7ToChar(extractSegs(f));
    if (c == ' ') return;   // digit éteint : ne rien conclure, ne rien écraser
    _disp[pos] = c;

    if (!(_disp[0] >= '0' && _disp[0] <= '9' &&
          _disp[1] >= '0' && _disp[1] <= '9' &&
          _disp[2] >= '0' && _disp[2] <= '9')) return;

    _dispValue = (_disp[0] - '0') * 100 +
                 (_disp[1] - '0') * 10  +
                 (_disp[2] - '0');

    // Hors séquence de réglage : l'afficheur montre la température de
    // l'eau — sauf juste après un bip, où il peut montrer la consigne
    // réglée depuis le panneau. Dans le doute on ne touche à rien : la
    // température de l'eau bouge lentement, quelques secondes sans mise
    // à jour ne coûtent rien, alors qu'une fausse valeur se propage
    // jusqu'à MQTT.
    if (!_awaitSetpoint) {
        if (displaySuspect()) return;
        _state.tempActual = _dispValue;
        _state.valid      = true;
        return;
    }

    // Séquence de réglage en cours : l'afficheur bascule sur la consigne,
    // mais pas instantanément et pas indéfiniment.
    uint32_t age = millis() - _pressMs;
    if (age < SPA_SETPOINT_SETTLE_MS) return;   // peut encore montrer l'eau
    if (age > SPA_SETPOINT_WINDOW_MS) return;   // déjà revenu à l'eau (stepTemp tranchera)

    // Une valeur identique à celle d'avant l'appui n'est pas une consigne :
    // un appui l'aurait forcément fait bouger.
    if (_dispValue == _dispBeforePress) return;

    _state.tempSet      = _dispValue;
    _state.tempSetValid = true;
    _awaitSetpoint      = false;
}

bool SpaProtocol::displaySuspect() const {
    return _beepSeen && (millis() - _lastBeepMs) < SPA_BEEP_DISPLAY_MS;
}

// ── Simulation bouton ─────────────────────────────────────────────────────────
//  On attend que la mainboard envoie le mot de scan correspondant au bouton,
//  puis on tire DATA bas pendant SPA_BTN_PULSE_US µs.
//  On répète jusqu'à confirmation (max SPA_BTN_REPEAT_MAX cycles).
void SpaProtocol::markCommandSent() {
    _lastCmdMs = millis();
}

// Arme la lecture de consigne qui suivra l'appui qu'on s'apprête à faire.
void SpaProtocol::beginSetpointRead() {
    _dispBeforePress = _dispValue;   // toute valeur différente sera la consigne
    _awaitSetpoint   = true;
    _pressMs         = millis();
    markCommandSent();
}

// ── Sonde de consigne au démarrage ───────────────────────────────────────────
// Séquence neutre : "+", retour de l'afficheur, "-". Voir SpaProtocol.h.
// Limite connue : si la consigne est déjà au maximum, le "+" ne monte pas
// et la sonde laisse le spa un cran plus bas.
void SpaProtocol::probeSetpoint() {
    if (_probeDone) return;
    if (!_state.valid) return;            // attendre une première lecture stable

    uint32_t now = millis();

    switch (_probeStep) {
    case 0:
        if (_state.tempSetValid) { _probeDone = true; return; }  // déjà connue
        if (now - _lastCmdMs < SPA_CMD_COOLDOWN_MS) return;
        beginSetpointRead();
        armButton(SPA_BTN_WORD_TEMP_UP);
        _probeStep = 1;
        LOG_PRINTLN("[SPA] sonde consigne 1/2 (+)");
        return;

    case 1:
        if (_awaitSetpoint) {
            if (now - _pressMs <= SPA_SETPOINT_WINDOW_MS) return;
            _awaitSetpoint = false;
            if (++_probeTries >= SPA_PROBE_MAX_TRIES) {
                _probeDone = true;
                LOG_PRINTLN("[SPA] sonde consigne abandonnee (aucune lecture)");
            } else {
                _probeStep = 0;   // nouvelle tentative
            }
            return;
        }
        // Valeur intermédiaire : pas encore la consigne d'origine.
        _state.tempSetValid = false;
        _probeRevertMs      = now;
        _probeStep          = 2;
        return;

    case 2:
        // Laisser l'afficheur revenir à la température de l'eau, sinon le
        // second appui serait interprété comme la suite du premier.
        if (now - _probeRevertMs < SPA_PROBE_REVERT_MS) return;
        beginSetpointRead();
        armButton(SPA_BTN_WORD_TEMP_DOWN);
        _probeStep = 3;
        LOG_PRINTLN("[SPA] sonde consigne 2/2 (-)");
        return;

    case 3:
        if (_awaitSetpoint) {
            if (now - _pressMs <= SPA_SETPOINT_WINDOW_MS) return;
            _awaitSetpoint = false;
            _probeDone     = true;
            LOG_PRINTLN("[SPA] sonde consigne : second appui illisible");
            return;
        }
        _probeDone = true;
        LOG_PRINTF("[SPA] consigne du spa = %d C (sonde neutre, spa inchange)\n",
                   _state.tempSet);
        return;
    }
}

// ── Superviseur : rapproche l'état lu de l'état voulu ─────────────────────────
void SpaProtocol::supervise() {
    if (armPending()) return;                    // injection en cours

    uint32_t since = millis() - _lastCmdMs;

    if (since >= SPA_CMD_COOLDOWN_MS) {
        // Power en premier : les autres fonctions en dépendent.
        if (applyTarget(_tPower,  _state.power,  SPA_BTN_WORD_POWER,  "power"))  return;
        if (applyTarget(_tFilter, _state.filter, SPA_BTN_WORD_FILTER, "filter")) return;
        if (applyTarget(_tHeater, _state.heater, SPA_BTN_WORD_HEATER, "heater")) return;
        if (applyTarget(_tBubble, _state.bubble, SPA_BTN_WORD_BUBBLE, "bubble")) return;
    }

    // Ici toutes les bascules sont satisfaites : reste la consigne.
    // Ces deux fonctions gèrent leur propre rythme ET leur délai
    // d'attente de lecture, elles doivent être appelées à chaque tour.
    if (_targetTemp >= 0) {
        stepTemp();
    } else {
        probeSetpoint();   // ne fait rien une fois la consigne connue
    }
}

// Retourne true si un appui vient d'être armé (→ on rend la main).
bool SpaProtocol::applyTarget(Target& t, bool actual, uint16_t scanWord,
                              const char* name) {
    if (t.want == WANT_NONE) return false;

    if ((actual ? WANT_ON : WANT_OFF) == t.want) {
        LOG_PRINTF("[SPA] %s -> %s confirme (%u appui%s)\n",
                   name, t.want == WANT_ON ? "ON" : "OFF",
                   t.tries, t.tries > 1 ? "s" : "");
        t.want  = WANT_NONE;
        t.tries = 0;
        return false;
    }

    if (t.tries >= SPA_CMD_MAX_TRIES) {
        LOG_PRINTF("[SPA] ERREUR: %s reste %s apres %u appuis - abandon\n",
                   name, actual ? "ON" : "OFF", t.tries);
        snprintf(_state.error, sizeof(_state.error), "%s no ack", name);
        t.want  = WANT_NONE;
        t.tries = 0;
        return false;
    }

    t.tries++;
    armButton(scanWord);
    markCommandSent();
    LOG_PRINTF("[SPA] %s: appui %u/%d (lu=%s, vise=%s)\n",
               name, t.tries, SPA_CMD_MAX_TRIES,
               actual ? "ON" : "OFF", t.want == WANT_ON ? "ON" : "OFF");
    return true;
}

// ── Convergence de la consigne de chauffe ────────────────────────────────────
// La consigne n'est lisible QUE pendant la fenêtre d'ajustement : hors
// de celle-ci l'afficheur montre la température de l'eau. Si on ne la
// connaît pas encore, un premier appui la fait apparaître (l'écart d'un
// cran qu'il introduit est rattrapé par la convergence elle-même).
void SpaProtocol::stepTemp() {
    if (_targetTemp < 0) return;

    // 1) Un appui est en vol : on attend sa lecture, sans réappuyer.
    //    Réappuyer à l'aveugle ferait dériver la consigne bien au-delà
    //    de la cible (constaté : 4 appuis "-" sur une lecture figée).
    if (_awaitSetpoint) {
        if (millis() - _pressMs <= SPA_SETPOINT_WINDOW_MS) return;
        _awaitSetpoint = false;
        LOG_PRINTF("[SPA] consigne illisible apres appui (affichage fige sur %d C)\n",
                   _dispValue);
        // On retombe dans le cas général : l'essai est décompté plus bas.
    }

    if (_tempTries >= SPA_TEMP_MAX_STEPS) {
        LOG_PRINTF("[SPA] ERREUR: consigne %d C non atteinte (lue=%s%d) - abandon\n",
                   _targetTemp, _state.tempSetValid ? "" : "?", _state.tempSet);
        snprintf(_state.error, sizeof(_state.error), "setpoint timeout");
        _targetTemp = -1;
        _tempTries  = 0;
        return;
    }

    if (_state.tempSetValid && _state.tempSet == _targetTemp) {
        LOG_PRINTF("[SPA] consigne %d C atteinte (%u appuis)\n",
                   _targetTemp, _tempTries);
        _targetTemp = -1;
        _tempTries  = 0;
        return;
    }

    if (millis() - _lastCmdMs < SPA_TEMP_STEP_MS) return;

    // 2) Nouvel appui. Tant que la consigne n'a jamais été lue, on monte
    //    d'un cran pour la faire apparaître ; l'écart introduit est
    //    rattrapé par la convergence.
    bool up = !_state.tempSetValid || (_state.tempSet < _targetTemp);

    beginSetpointRead();
    _tempTries++;
    armButton(up ? SPA_BTN_WORD_TEMP_UP : SPA_BTN_WORD_TEMP_DOWN);

    if (_state.tempSetValid) {
        LOG_PRINTF("[SPA] consigne %d -> %d C (%s, essai %u)\n",
                   _state.tempSet, _targetTemp, up ? "+" : "-", _tempTries);
    } else {
        LOG_PRINTF("[SPA] consigne inconnue - appui pour l'afficher (affiche %d C)\n",
                   _dispValue);
    }
}

// ── loop() ────────────────────────────────────────────────────────────────────
void SpaProtocol::loop() {
    uint16_t raw;
    while (popFrame(raw)) {
#ifdef SPA_DEBUG_CALIBRATION
        SpaDebug::instance().processFrame(raw);  // applique sa propre inversion
#endif
        // DATA actif-bas : on passe en espace canonique (cf. Config.h).
        // Le décodage tourne AUSSI en calibration, pour que le superviseur
        // dispose du retour d'état (sinon 'f' appuierait dans le vide).
        handleFrame((uint16_t)~raw);
    }

#ifdef SPA_DEBUG_CALIBRATION
    SpaDebug::instance().tick();
#else
    // Battement périodique pour la visibilité distante (telnet). Espacé :
    // les changements d'état sont déjà tracés par le callback, inutile
    // de noyer la console.
    uint32_t nowMs = millis();
    if (nowMs - _lastDumpMs >= SPA_HEARTBEAT_MS) {
        _lastDumpMs = nowMs;
        if (_frameRxCount == 0) {
            LOG_PRINTLN("[SPA] WARN: aucune trame recue depuis le boot (ISR ?)");
        } else {
            LOG_PRINTF("[SPA] rx=%lu pwr=%d flt=%d heat=%d(atteint=%d) bbl=%d eau=%d%s consigne=%d%s ovr=%lu realign=%lu%s%s\n",
                       (unsigned long)_frameRxCount,
                       _state.power, _state.filter, _state.heater,
                       _state.heatReached, _state.bubble,
                       _state.tempActual, _state.valid ? "C" : "C?",
                       _state.tempSet, _state.tempSetValid ? "C" : "C?",
                       (unsigned long)_overruns, (unsigned long)_realigns,
                       _state.error[0] ? " ERR=" : "", _state.error);
        }
    }
#endif

    supervise();
}

bool SpaProtocol::acceptFrame(uint16_t f) {
    int seen = 1; // la trame courante compte
    for (int i = 0; i < RECENT_N; i++) {
        if (_recent[i] == f) seen++;
    }
    _recent[_recentIdx] = f;
    _recentIdx = (uint8_t)((_recentIdx + 1) % RECENT_N);
    return seen >= SPA_FRAME_VALID_COUNT;
}

// frame est CANONIQUE (déjà inversée par loop()).
void SpaProtocol::handleFrame(uint16_t frame) {
    _frameRxCount++;
    _lastRawSeen = frame;

    if (!acceptFrame(frame)) return;

    // Trame digit ? (exactement un sélecteur de position)
    uint16_t sel = frame & SPA_SEL_MASK;
    if (sel != 0 && (sel & (sel - 1)) == 0) {
        applyDigitFrame(frame);
    } else if (frame & SPA_LED_FRAME_BIT) {
        // --- Décodage LED ---
        // Bit noBeep effacé = le panneau bipe = un bouton vient d'être
        // pressé (par nous ou par l'utilisateur). L'afficheur va
        // probablement basculer sur la consigne.
        if (!(frame & SPA_LED_NO_BEEP)) {
            _lastBeepMs = millis();
            _beepSeen   = true;
        }

        bool heatOn   = (frame & SPA_LED_HEATER_ON)   != 0;
        bool heatStby = (frame & SPA_LED_HEATER_STBY) != 0;
        _state.power       = (frame & SPA_LED_POWER_MASK)  != 0;
        _state.filter      = (frame & SPA_LED_FILTER_MASK) != 0;
        _state.bubble      = (frame & SPA_LED_BUBBLE_MASK) != 0;
        _state.heater      = heatOn || heatStby;
        _state.heatReached = heatStby;   // consigne atteinte : veille
    }
    // CUE et mots de scan : rien à décoder.

    // --- Callback si changement ---
    bool changed =
        _state.power       != _prevState.power       ||
        _state.filter      != _prevState.filter      ||
        _state.heater      != _prevState.heater      ||
        _state.heatReached != _prevState.heatReached ||
        _state.bubble      != _prevState.bubble      ||
        _state.tempActual  != _prevState.tempActual  ||
        _state.tempSet     != _prevState.tempSet;

    if (changed && _onStateChanged) {
        _onStateChanged(_state);
        _prevState = _state;
    }

}

// ── Getters état ─────────────────────────────────────────────────────────────
SpaState SpaProtocol::getState() const {
    return _state;
}

// ── Commandes publiques ───────────────────────────────────────────────────────
// Les commandes n'agissent pas : elles déclarent l'état voulu. Le
// superviseur se charge d'appuyer, de vérifier le retour LED et de
// réessayer. Redemander la même chose ne relance pas les compteurs.
static inline void setTarget(int8_t& want, uint8_t& tries, bool on) {
    want  = on ? 1 : 0;   // WANT_ON / WANT_OFF
    tries = 0;
}

void SpaProtocol::cmdPower(bool on)  { setTarget(_tPower.want,  _tPower.tries,  on); }
void SpaProtocol::cmdFilter(bool on) { setTarget(_tFilter.want, _tFilter.tries, on); }
void SpaProtocol::cmdHeater(bool on) { setTarget(_tHeater.want, _tHeater.tries, on); }
void SpaProtocol::cmdBubble(bool on) { setTarget(_tBubble.want, _tBubble.tries, on); }
void SpaProtocol::cmdSetTemp(int target) {
    if (target < SPA_TEMP_MIN) target = SPA_TEMP_MIN;
    if (target > SPA_TEMP_MAX) target = SPA_TEMP_MAX;
    _targetTemp    = target;
    _tempTries     = 0;
    _awaitSetpoint = false;
    _state.error[0] = '\0';
}
