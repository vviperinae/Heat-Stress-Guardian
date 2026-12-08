# Demo guide (6 to 7 minutes)

## Controls cheat sheet
| Control | Does |
|---|---|
| Joystick UP, short press | check-in: resets inactivity, answers the fall question |
| Joystick UP, hold 2 s | SOS |
| Joystick DOWN, hold 1 s | clear the alarms on the unit |
| Joystick RIGHT | next LCD page (HOME, WORKER, SENSORS, SYSTEM) |
| DIP SW1 on | DEMO mode: pot 2 = air temperature 25 to 45 C, pot 1 = workload |
| DIP SW1 off | LIVE mode: real DHT11, pot 2 = sunlight, workload from movement |
| DIP SW2 | same as joystick UP (flip on and off quickly; on for 2 s = SOS) |
| Arduino monitor: `k` | clear alarms from the console |

Do not press joystick left or centre (they share the Arduino UART pins).

## Before the audience arrives
1. `docker compose up -d` in `dashboard-stack`, open http://localhost:3000. Check `docker compose logs telegraf` shows no errors.
2. Hotspot on (2.4 GHz), Ethernet cable plugged into the lab LAN.
3. Power the unit. On the SYSTEM page you want `ETH:ok` (or `WIFI:ok`), `Joy ok U0 D0 R0` and a rising `Seq`.
4. Dashboard: Worker status SAFE, Uplink in use ETHERNET, Seconds since last reading under 3.
5. Arduino console open and printing one line per second. Start it before the demo so LINK LOST can trigger later.
6. Rehearse every "break" step once. Do not claim anything you did not see work.

## Script
**1. Problem and pitch (45 s).** "Outdoor workers can suffer heat illness without noticing, and a fixed temperature reading does not tell you who is at risk. This unit measures the environment and the body, and warns the worker even with no network."

**2. Architecture (30 s).** Show `architecture.svg`. Layer 1: the unit alarms alone. Layer 2: Arduino console raises LINK LOST. Layer 3: Docker dashboard. Uplink: Ethernet in the lab, WiFi as backup.

**3. Live dashboard (45 s).** Switch to Grafana. Point out the readings arriving from the real board and the "Data source: LIVE sensors" tile. Breathe on the DHT11: humidity and WBGT jump. Keep the board moving or tap joystick UP every 20 s so the inactivity timer (30 s warning, 40 s alarm) does not start.

**4. Heat risk and prediction (90 s).** Flip DIP SW1 on (DEMO). Set pot 1 to the middle (medium work). Move pot 2 slowly:

| pot 2 | air temp | WBGT | risk at medium work |
|---|---|---|---|
| 0.2 | 29 C | 25.5 | safe |
| 0.3 to 0.4 | 31 to 33 C | 27.3 to 29.2 | caution |
| 0.5 | 35 C | 31.0 | warning |
| 0.6 and up | 37 C | 32.9 | danger |

Sweep from 0.3 to 0.5 over about 30 s so the countdown "Danger in N min" appears on the LCD HOME page and on the dashboard. Say what the voice says when warning and danger are reached. Heavier work (pot 1 high) lowers the limits.

**5. Fall and the question (90 s).** Shake the board hard, then hold it completely still for 2 s.
- The unit says "Fall detected. Press up if you are okay." LED blinks blue, LCD last line shows `FALL? push joy UP`, the dashboard shows "Fall question: ASKING WORKER".
- Press joystick UP once: no alarm. "This cuts false alarms."
- Repeat, this time do nothing for 10 s: red blinking, beeps, flag FALL on the dashboard and the Arduino console. Clear it with joystick DOWN held 1 s.

**6. Break things on purpose (90 s).**
- Pull the wire between LPC p13 and Arduino D2: within 3 s the console prints `LINK LOST` and its LED blinks fast. The unit and dashboard keep working: the layers are independent. Plug it back: `LINK RESTORED`.
- Pull the Ethernet cable: within about 10 s the dashboard tile "Uplink in use" changes to WIFI and data keeps flowing.
- Turn the hotspot off: after about 12 s the Worker status tile turns purple LINK LOST. The unit still alarms locally (raise pot 2 to danger to show it).

**7. Close (30 s).** Measured sensor error (use your own numbers), the repo, and the honest limits below.

## What you can claim
- Measures temperature, humidity and movement, estimates WBGT, predicts minutes to danger from a 60 s trend.
- Asks before a fall alarm; speaks voice prompts; works with no network.
- Three layers; Ethernet main uplink with WiFi backup; live Grafana dashboard with history; one Docker command.
- Only claim an item if you saw it work in the rehearsal.

## Be honest about
- WBGT is estimated, no black-globe sensor; limits are NIOSH-based placeholders raised by 1.0 C.
- DEMO mode simulates temperature with a pot. The activity class is a hand-set rule, not a trained model.
- The public broker is not private; the dashboard needs the laptop to have internet.
- One unit only: the "supervisor view" shows that one worker.

## If something goes wrong
| Symptom | Check |
|---|---|
| Dashboard empty | `docker compose logs telegraf`; same topic in all three places; HiveMQ web client subscribed to the topic shows JSON? |
| ETH stays `--` on SYSTEM page | cable and lab firewall for TCP 1883 (`Test-NetConnection broker.hivemq.com -Port 1883`); or use the laptop broker (see README) |
| WiFi never up | hotspot must be 2.4 GHz; ESP LED: fast blink = no WiFi, short blink every 3 s = no broker, steady on = connected |
| Joystick does nothing | SYSTEM page shows raw levels: idle U0 D0 R0 and 1 when pressed. If it shows `Joy OFF`, set `JOY_ACTIVE_HIGH` the other way in `main.cpp` |
| Unit silent | `voice_data.h` missing or `SOUND_ON false`; raise `VOICE_GAIN` (max about 0.0035) |
| Alarm will not stop | joystick DOWN held 1 s, or `k` in the Arduino monitor |
| Board hangs on title screen | RAM: set `USE_ETHERNET 0` and rebuild |
