# Heat Stress Guardian

A wearable heat-stress safety unit on the LPC1768 (mbed Application Board). It measures temperature, humidity and movement, estimates WBGT, predicts the minutes left until danger, detects falls and inactivity, and talks to the worker. A supervisor sees the worker on a Grafana dashboard, but the alarms never depend on the network.

## Layers
1. **Unit (LPC1768)**: sensing, risk logic, LED, buzzer, voice, LCD, joystick. Works alone.
2. **Arduino console**: reads the unit's status line over UART, prints it, raises `LINK LOST` after 3 s of silence, can clear alarms and change the warning limit.
3. **Dashboard (Docker)**: MQTT -> Telegraf -> InfluxDB -> Grafana. Uplink is Ethernet (lab LAN) with the ESP-01S WiFi as backup.

See `architecture.svg`.

## Folder map
| Path | What |
|---|---|
| `lpc/main.cpp`, `lpc/voice_data.h` | mbed OS 6 project for the LPC1768 |
| `esp01s_bridge/esp01s_bridge.ino` | ESP-01S WiFi uplink |
| `arduino_console/arduino_console.ino` | supervisor console |
| `dashboard-stack/` | `docker compose up -d` |
| `tools/make_voice.py` | rebuilds `voice_data.h` from the phrases |

## Set up
1. **One topic everywhere.** `MQTT_TOPIC` in `lpc/main.cpp`, `TOPIC` in `esp01s_bridge.ino` and `MQTT_TOPIC` in `dashboard-stack/.env` must be identical. The broker is public, so keep the topic long and random.
2. **Dashboard.** `cd dashboard-stack && docker compose up -d`, then open http://localhost:3000 (view without login, or admin / hsgadmin). The dashboard is provisioned automatically.
3. **LPC.** Mbed Studio, mbed OS 6, copy `main.cpp` and `voice_data.h` into the project, add the `C12832A1Z` library, build and flash. Lab LAN cable into the LPC Ethernet jack.
   - `USE_ETHERNET 1` and `USE_WIFI 1`: Ethernet is the main uplink, WiFi takes over while Ethernet is down.
   - If the build runs out of RAM or the board hangs on the title screen, set `USE_ETHERNET 0` (WiFi only).
4. **ESP-01S.** Arduino IDE, ESP8266 board package, board "Generic ESP8266 Module", 1 MB flash, library PubSubClient. Set `WIFI_NAME` and `WIFI_PASS` (2.4 GHz only). Flash with GPIO0 held low, then move the module to the breadboard.
5. **Arduino.** Upload `arduino_console.ino`, open the serial monitor at 115200 baud.

## Wiring (final setup)
| From | To |
|---|---|
| LPC GND | blue rail; Arduino GND also to the blue rail |
| LPC VOUT (p40) | red rail (3.3 V only) |
| LPC p29 | DIP SW1 (demo / data) |
| LPC p22 | DIP SW2 (check-in, alternative to joystick up) |
| LPC p21 | DHT11 DATA (VCC to red rail, GND to blue rail) |
| LPC p13 (tx) | Arduino D2 |
| Arduino D3 | LPC p14 (rx), direct |
| LPC p9 | ESP RX |
| ESP TX | LPC p10 |
| ESP VCC and EN (CH_PD) | red rail |
| ESP GND | blue rail |

The joystick, LCD, speaker, RGB LED, pots, LM75 and accelerometer are on the Application Board. Joystick left and centre share p13 and p14 with the Arduino UART, so they are not used.

## Data format
The unit sends `S,seq,temp10,rh,wbgt10,risk,flags,mins,act,demo,ask` once a second to the Arduino (and to the ESP while Ethernet is down). Both uplinks publish the same JSON:
`seq, temp, rh, wbgt, risk (0 safe, 1 caution, 2 warning, 3 danger), flags, mins (-1 no trend), act (0 rest, 1 light, 2 heavy), demo, ask, sos, fall, inact, fault, via (1 Ethernet, 2 WiFi)`.
`flags` bits: 1 SOS, 2 fall alarm, 4 no movement, 8 sensor fault.

## Method and limits
- WBGT = 0.7 x wet bulb (Stull approximation) + 0.2 x globe + 0.1 x air. There is no black-globe sensor: the "sun" pot adds to the globe term in LIVE mode.
- Limits come from the NIOSH 2016 alert and exposure equations for three workload classes, raised by 1.0 C for demonstration. They are placeholders, not a certified safety limit.
- "Danger in N min" is a straight-line fit through the last 60 s of WBGT.
- Activity (rest, light, heavy) is a small hand-set decision tree on accelerometer window features. Falls and inactivity are threshold rules.
- The DHT11 is a low-cost sensor (datasheet about +-2 C and +-5 % RH).
