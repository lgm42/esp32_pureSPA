# intex-spa-esp32

Pilotage WiFi d'un spa Intex PureSpa SB-H20 avec ESP32 — interface web + MQTT Home Assistant.

## Architecture

```
Spa mainboard ──5V bus (CLK/DATA/HOLD)──> Level Shifter 5V↔3.3V ──> ESP32
                                                                        │
                                                              WiFi (MQTT + HTTP)
                                                                        │
                                                        ┌───────────────┴──────────────┐
                                                        │ Home Assistant (MQTT)         │
                                                        │ Navigateur web (port 80)      │
                                                        └──────────────────────────────┘
```

## Pinout ESP32

| GPIO | Signal spa | Couleur fil | Direction                                  |
|------|------------|-------------|--------------------------------------------|
| 18   | DATA       | jaune       | Bidirectionnel (lecture + pull-low bouton) |
| 19   | CLK        | vert        | Entrée                                     |
| 21   | LATCH      | blanc       | Entrée                                     |

Level-shifter bidirectionnel requis (ex : BSS138 ou TXB0104).  
Alimentation : 5V depuis le spa → régulateur 3.3V pour l'ESP32.

## Pré-requis

- PlatformIO CLI (`pio`)
- Python 3 (pour le pre-script)

## Configuration

Éditer `include/Config.h` :
- `WIFI_SSID` / `WIFI_PASSWORD`
- `MQTT_SERVER`
- Les mots de scan boutons `SPA_BTN_WORD_*` (à calibrer avec un analyseur logique)

## Build

```bash
pio run                  # compile (génère include/web_site.h automatiquement)
pio run --target upload  # flash
pio device monitor       # console série
```

## Interface web

Accès via `http://intex-spa.local` (ou l'IP de l'ESP32).

## API REST

| Méthode | URL            | Body JSON                        |
|---------|----------------|----------------------------------|
| GET     | /api/state     | —                                |
| POST    | /api/command   | `{"cmd":"power","value":"on"}`   |
|         |                | `{"cmd":"filter","value":"off"}` |
|         |                | `{"cmd":"heater","value":"on"}`  |
|         |                | `{"cmd":"bubble","value":"on"}`  |
|         |                | `{"cmd":"temp","value":"28"}`    |

## Home Assistant

Copier le contenu de `home_assistant.yaml` dans `configuration.yaml`.  
Redémarrer HA après modification.

## Ajouter des fichiers web

Déposer n'importe quel fichier dans `www/` (HTML, CSS, JS, images…).  
Le pre-script `scripts/generate_web_site_h.py` les compresse (gzip) et les  
intègre automatiquement dans `include/web_site.h` à chaque `pio run`.

## Calibration des mots de scan boutons

Les valeurs `SPA_BTN_WORD_*` dans `Config.h` sont des estimations.  
Pour les calibrer sur votre modèle :
1. Activer les logs série (`pio device monitor`)
2. Appuyer manuellement sur chaque bouton du panneau
3. Observer les trames 16 bits reçues juste avant le beep de confirmation
4. Reporter ces valeurs dans `Config.h`
