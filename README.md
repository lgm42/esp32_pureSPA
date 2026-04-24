# esp32_pureSPA

Home Assistant bridge for the **Intex PureSpa SB-H20**, running on an ESP32
(PlatformIO + Arduino framework). The ESP32 sits next to the spa's control
panel, taps the 3-wire serial bus that links the panel to the pump mainboard,
decodes status frames, and can simulate button presses. State is exposed to
Home Assistant via MQTT auto-discovery and to a minimal local web UI with
WebSocket live updates.

## Credits

Two prior works inspired this project:

- [`esp8266-intexsbh20`](https://github.com/jnsbyr/esp8266-intexsbh20) by
  **jnsbyr** — the primary public reference for the SB-H20 3-wire bus:
  frame layout, multi-drop behaviour, button-signalling timing.
  Licensed **CC-BY-NC-SA-4.0** (non-commercial, copyleft), so none of its
  source code is reused here — only the protocol documentation (frame
  structure, timing, docblock figure) from the file headers is cited, as
  factual specification data.
- [`PicoW-Intex-PureSpa`](https://github.com/RealByron/PicoW-Intex-PureSpa)
  by **RealByron** — MIT-licensed ESPHome component for the Pico W. The
  concrete 16-bit switch telegrams, LED bit masks and 7-segment glyph
  table used by `sbh20_interface.cpp` come from this project and are
  credited in-file.

Differences here:
- ESP32-S3 (standard GPIO + interrupts) instead of ESP8266 / RP2040 (PIO)
- Direct Home Assistant integration via MQTT discovery (no ESPHome, no
  manual YAML) using
  [`dereibims/HomeAssistantManager`](https://github.com/dereibims/HomeAssistantManager)
- Minimal built-in web UI (served from LittleFS, WebSocket realtime)
- Configuration via captive portal (WiFiManager) + JSON on LittleFS

## Status

First-pass complete and **untested on hardware**. The bus driver, HA
bridge, web UI, config store and OTA are all in place. Expect to iterate
on the bus driver once a logic analyser confirms the timings on the real
panel.

## Hardware

- ESP32-S3 Super Mini
- 3-wire tap on the cable between the control panel and the pump unit:
  clock, data, latch
- TTL level shifter on the three signal lines (the bus is 5 V)
- Power derived from the spa's existing 5 V DC supply (do **not** introduce
  mains wiring)

Default pin assignments (see [`include/app_config.h`](include/app_config.h)):

| Signal | GPIO |
|---|---|
| CLOCK | 3 |
| DATA | 4 |
| LATCH | 5 |
| Status LED | 21 |

DATA is configured as `OUTPUT_OPEN_DRAIN` so the line is high-Z at rest
(read by the panel/mainboard normally) and briefly pulled low during a
button injection, without needing to flip pinMode from the ISR.

## Build & flash

```sh
pio run                 # build firmware
pio run -t uploadfs     # upload LittleFS (web UI assets + config)
pio run -t upload       # flash firmware
pio device monitor      # serial log
```

First boot: the device creates a `PureSpa-Setup` WiFi AP. Connect to it,
open the captive portal, enter home WiFi credentials + MQTT broker details.
Values are persisted to LittleFS (`/config.json`).

## Exposed entities

Mapped from the topics published by the reference project, minus the
SJB-HS-only features (disinfection, jets) which the SB-H20 lacks.

| Entity | Type | jnsbyr topic | Notes |
|---|---|---|---|
| Power | switch | `pool/power` | toggle button on the panel |
| Filter pump | switch | `pool/filter` | |
| Heater | switch | `pool/heater` | requested state |
| Heating active | binary_sensor | `pool/heater` | derived: `on` vs `standby` |
| Bubble | switch | `pool/bubble` | |
| Temperature up | button | — | one tap = +1 °C |
| Temperature down | button | — | one tap = −1 °C |
| Water temperature | sensor (°C) | `pool/water/tempAct` | |
| Target temperature | sensor (°C) | `pool/water/tempSet` | not published until known (mainboard reports −99 at power-up) |
| Error code | sensor | `pool/error` | numeric code — template in HA if you want the string |
| WiFi RSSI | sensor (dBm) | `wifi/rssi` | |

Device metadata (`pool/model`, `wifi/version`) is registered via the
HomeAssistantManager device entity; online/offline (`wifi/state`) is the
MQTT LWT. The local web UI shows the same values over WebSocket.

## License

MIT — see [LICENSE](LICENSE). The RealByron project is MIT-compatible;
jnsbyr's project is CC-BY-NC-SA-4.0 and only its protocol documentation
is cited here (no source code is copied from it).
