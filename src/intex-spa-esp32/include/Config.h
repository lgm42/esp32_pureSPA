#pragma once

// ============================================================
//  INTEX SPA ESP32 — Configuration centrale
// ============================================================

// --- WiFi ---
// SSID / mot de passe NE SONT PLUS hardcodés ici : gérés par WiFiManager.
// Au premier boot (ou après "Oublier le WiFi") l'ESP32 démarre en point
// d'accès "intex-spa-setup" avec portail captif pour la configuration.
#define WIFI_HOSTNAME    "intex-spa"

// --- MQTT (valeurs par défaut au premier boot) ---
// Modifiables ensuite via le portail captif WiFiManager OU via la page
// /settings.html du serveur web embarqué (persistées en NVS).
#define MQTT_SERVER      "homeassistant.local"
#define MQTT_PORT        1883
#define MQTT_USER        ""
#define MQTT_PASSWORD    ""
#define MQTT_CLIENT_ID   "intex-spa-esp32"

// ── Auto-découverte Home Assistant ──────────────────────────────────
// L'ESP32 publie lui-même sa configuration : HA crée l'équipement et
// toutes ses entités, sans rien coller dans configuration.yaml.
// (home_assistant.yaml reste fourni pour une déclaration manuelle.)
#define HA_DISCOVERY_PREFIX   "homeassistant"
#define HA_DEVICE_NAME        "Spa Intex"
#define HA_DEVICE_MANUF       "Intex"
#define HA_DEVICE_MODEL       "PureSpa (panneau 16 bits)"
#define HA_DEVICE_SW          "1.0"
// PubSubClient plafonne à 256 o par défaut : trop peu pour une charge
// utile de découverte, qui serait rejetée sans le moindre message.
#define MQTT_BUFFER_SIZE      1024

// Racine de tous les topics. Un seul endroit à changer.
#define MQTT_BASE             "spa"

// Topics publiés (état)
#define MQTT_PUB_POWER        MQTT_BASE "/power"
#define MQTT_PUB_FILTER       MQTT_BASE "/filter"
#define MQTT_PUB_HEATER       MQTT_BASE "/heater"
// Chauffe en on/off strict, pour l'interrupteur HA : le topic ci-dessus
// vaut on/standby/off et ne peut pas piloter un switch.
#define MQTT_PUB_HEATER_ON    MQTT_BASE "/heaterOn"
#define MQTT_PUB_BUBBLE       MQTT_BASE "/bubble"
#define MQTT_PUB_TEMP_ACT     MQTT_BASE "/water/tempAct"
#define MQTT_PUB_TEMP_SET     MQTT_BASE "/water/tempSet"
#define MQTT_PUB_ERROR        MQTT_BASE "/error"
#define MQTT_PUB_WIFI_STATE   MQTT_BASE "/wifi/state"
#define MQTT_PUB_WIFI_RSSI    MQTT_BASE "/wifi/rssi"

// Topics souscrits (commandes)
#define MQTT_SUB_CMD_POWER    MQTT_BASE "/command/power"
#define MQTT_SUB_CMD_FILTER   MQTT_BASE "/command/filter"
#define MQTT_SUB_CMD_HEATER   MQTT_BASE "/command/heater"
#define MQTT_SUB_CMD_BUBBLE   MQTT_BASE "/command/bubble"
#define MQTT_SUB_CMD_TEMP     MQTT_BASE "/command/water/tempSet"

// ============================================================
//  PINOUT ESP32
//
//  Connecteur spa 5 fils (couleurs câble réel) :
//    Pin 1 : +5V    (rouge)
//    Pin 2 : GND    (noir)
//    Pin 3 : DATA   (jaune) — données 16 bits + pull-low bouton
//    Pin 4 : CLK    (vert)  — horloge ~100 kHz
//    Pin 5 : LATCH  (blanc) — actif BAS pendant la trame (gate,
//                              lu dans l'ISR CLK ; pas d'IT dédiée)
//
//  Câblage avec level-shifter bidirectionnel 5V<->3.3V :
//
//    Spa 5V    (rouge) --> HV_VCC    LV_VCC --> 3.3V ESP32
//    Spa GND   (noir)  --> HV_GND    LV_GND --> GND  ESP32
//    Spa DATA  (jaune) --> HV_A1  <> LV_B1  --> GPIO 18  (bidirectionnel)
//    Spa CLK   (vert)  --> HV_A2  -> LV_B2  --> GPIO 19  (entrée seule)
//    Spa LATCH (blanc) --> HV_A3  -> LV_B3  --> GPIO 21  (entrée seule)
//
//  GPIO 18 (DATA) est bidirectionnel :
//    - Normalement INPUT_PULLUP pour lire les 16 bits
//    - Passe en OUTPUT LOW pendant ~2us pour simuler bouton
// ============================================================

#define SPA_PIN_DATA   18
#define SPA_PIN_CLK    19
#define SPA_PIN_HOLD   21

// ============================================================
//  Paramètres protocole
// ============================================================
#define SPA_FRAME_BITS          16
#define SPA_CYCLE_MS            20
// Ring buffer trames ISR -> tache. DOIT rester 256 : les index head/tail
// sont des uint8_t dont le wrap naturel fait le modulo.
#define SPA_RING_SIZE           256
#define SPA_BTN_PULSE_US        2
#define SPA_BTN_DELAY_US        4
#define SPA_BTN_REPEAT_MAX      100
#define SPA_FRAME_VALID_COUNT   3

#define SPA_TEMP_MIN            20
#define SPA_TEMP_MAX            40

// ============================================================
//  Pilotage en boucle fermée
//
//  Un bouton est un TOGGLE : on ne peut pas "écrire" un état, on
//  demande une bascule et on vérifie le retour LED. La mainboard
//  ignore les appuis trop rapprochés (constaté expérimentalement),
//  d'où le délai entre deux commandes.
// ============================================================
#define SPA_CMD_COOLDOWN_MS     3000   // entre 2 appuis marche/arrêt
#define SPA_TEMP_STEP_MS        1000   // entre 2 appuis +/- (même touche)
#define SPA_CMD_MAX_TRIES       4      // avant abandon + log d'erreur
#define SPA_TEMP_MAX_STEPS      30     // garde-fou convergence consigne

// Fenêtre de lecture de la CONSIGNE après un appui +/-.
//   - avant SETTLE : l'afficheur peut encore montrer la température de
//     l'eau, on ignore.
//   - après WINDOW : l'afficheur est revenu à la température de l'eau,
//     la lecture a échoué.
// NE PAS se fier au clignotement de l'afficheur : une seule trame digit
// blanche parasite suffisait à faire passer la température de l'eau pour
// une consigne (bug constaté).
#define SPA_SETPOINT_SETTLE_MS   400
#define SPA_SETPOINT_WINDOW_MS  2500

// Après un BIP (bit noBeep effacé = un bouton vient d'être pressé, par
// nous OU par l'utilisateur au panneau), l'afficheur peut montrer la
// consigne au lieu de la température de l'eau. Pendant ce délai on
// s'interdit donc de mettre à jour la température de l'eau : sans ça,
// régler la consigne au panneau fait sauter la température lue.
#define SPA_BEEP_DISPLAY_MS     4000

// Sonde de consigne au démarrage (Home Assistant envoie une consigne
// numérique : il faut connaître la valeur courante avant de converger).
// Délai laissé à l'afficheur pour revenir à la température de l'eau
// entre les deux appuis de la sonde — doit dépasser SPA_BEEP_DISPLAY_MS.
#define SPA_PROBE_REVERT_MS     6000
#define SPA_PROBE_MAX_TRIES     3

// ============================================================
//  CONSTANTES PROTOCOLE — espace CANONIQUE (= trame inversée)
//
//  IMPORTANT : la mainboard pilote DATA en actif-bas. Toutes les
//  constantes ci-dessous sont exprimées APRÈS inversion (~frame),
//  comme dans la référence jnsbyr. Le code applique l'inversion en
//  sortie du ring buffer — ne jamais comparer une trame brute à ces
//  valeurs.
//
//  Confirmé expérimentalement le 2026-08-14 : capture UNK=0, rej=0.5%,
//  affichage « 038C » cohérent avec la température réelle.
// ============================================================

// Trame de synchronisation, émise en continu entre les autres.
#define SPA_CUE_FRAME           0x0100
// Bit présent sur toutes les trames d'état LED.
#define SPA_LED_FRAME_BIT       0x4000

// --- Mots de scan clavier ---
// Émis par la mainboard à ~40 Hz chacun. Ce N'EST PAS un appui : c'est
// la fenêtre pendant laquelle on tire DATA bas pour simuler l'appui.
#define SPA_BTN_WORD_POWER      (SPA_CUE_FRAME | 0x0400)  // 0x0500
#define SPA_BTN_WORD_FILTER     (SPA_CUE_FRAME | 0x0002)  // 0x0102
#define SPA_BTN_WORD_HEATER     (SPA_CUE_FRAME | 0x8000)  // 0x8100
#define SPA_BTN_WORD_BUBBLE     (SPA_CUE_FRAME | 0x0008)  // 0x0108
#define SPA_BTN_WORD_TEMP_UP    (SPA_CUE_FRAME | 0x1000)  // 0x1100
#define SPA_BTN_WORD_TEMP_DOWN  (SPA_CUE_FRAME | 0x0080)  // 0x0180
#define SPA_BTN_WORD_TEMP_UNIT  (SPA_CUE_FRAME | 0x2000)  // 0x2100

// --- Masques LED (trames portant SPA_LED_FRAME_BIT) ---
// Vérifiés en actionnant chaque fonction : POWER, FILTER, HEATER
// (ON / STBY = consigne atteinte). BUBBLE repris de jnsbyr.
#define SPA_LED_POWER_MASK      0x0001
#define SPA_LED_FILTER_MASK     0x1000
#define SPA_LED_HEATER_ON       0x0080
#define SPA_LED_HEATER_STBY     0x0200
#define SPA_LED_BUBBLE_MASK     0x0400
#define SPA_LED_NO_BEEP         0x0100

// --- Afficheur 7 segments : 4 digits MULTIPLEXÉS ---
// Une trame = UN digit. Le sélecteur indique la position, les bits
// segment le glyphe. Il n'y a donc pas de "décalage" de digits dans
// une trame unique (l'ancien modèle SPA_SEG_DIGIT_*_SHIFT était faux).
#define SPA_SEL_DIGIT1          0x0040
#define SPA_SEL_DIGIT2          0x0020
#define SPA_SEL_DIGIT3          0x0800
#define SPA_SEL_DIGIT4          0x0004
#define SPA_SEL_MASK            (SPA_SEL_DIGIT1 | SPA_SEL_DIGIT2 | \
                                 SPA_SEL_DIGIT3 | SPA_SEL_DIGIT4)

#define SPA_SEG_A               0x2000
#define SPA_SEG_B               0x1000
#define SPA_SEG_C               0x0200
#define SPA_SEG_D               0x0400
#define SPA_SEG_E               0x0080
#define SPA_SEG_F               0x0008
#define SPA_SEG_G               0x0010
#define SPA_SEG_DP              0x8000

// ============================================================
//  Timings généraux
// ============================================================
#define MQTT_RECONNECT_INTERVAL_MS   5000
#define MQTT_PUBLISH_INTERVAL_MS     10000

// Battement d'état sur telnet en production (les changements d'état sont
// tracés en plus, à l'instant où ils surviennent).
#define SPA_HEARTBEAT_MS             10000

// ============================================================
//  MODE DEBUG / CALIBRATION
//
//  Décommenter SPA_DEBUG_CALIBRATION pour activer.
//  En mode calibration :
//    - WiFi + serveur telnet (port 23) ACTIFS (pour debug distant)
//    - MQTT et serveur web HTTP désactivés
//    - Chaque trame unique reçue est affichée sur Serial ET telnet
//    - Les transitions (changements de trame) sont marquées >>>
//    - Un résumé toutes les SPA_DEBUG_SUMMARY_MS ms liste
//      toutes les trames vues et leur fréquence d'apparition
//    - Commandes interactives (Serial ou telnet) :
//        'r' → reset statistiques
//        'b' → afficher bits de la dernière trame
//        's' → résumé immédiat
//        'h' → aide
//
//  NB : WiFi peut très légèrement perturber les ISR sur ESP32.
//       Si vous voyez des trames corrompues, commenter le SPA_DEBUG_CALIBRATION
//       ci-dessous et utiliser un câble USB pour le serial à la place.
// ============================================================

//#define SPA_DEBUG_CALIBRATION      // Decommenter pour le sniffer de calibration

#ifdef SPA_DEBUG_CALIBRATION
  #define SPA_DEBUG_SUMMARY_MS    5000   // Résumé toutes les 5s
  #define SPA_DEBUG_MAX_FRAMES    64     // Nb max de trames uniques trackées

  // Anti-bruit : une trame n'est acceptée que si sa valeur exacte a été
  // vue >= VALID_N fois dans la fenêtre des RECENT_WINDOW dernières trames
  // (~100 ms à 2600 trames/s, soit ~5 cycles de 20 ms). Les corruptions
  // à 1 bit sont aléatoires -> ne se répètent pas -> rejetées.
  #define SPA_DEBUG_VALID_N       3
  #define SPA_DEBUG_RECENT_WINDOW 256    // DOIT rester 256 (wrap uint8_t)

  // Throttle des logs par type (anti-flood telnet/serial)
  #define SPA_DEBUG_LED_LOG_MS    1000   // min entre 2 lignes [LED]
  #define SPA_DEBUG_DISP_LOG_MS   500    // min entre 2 lignes [DISP]
#endif
