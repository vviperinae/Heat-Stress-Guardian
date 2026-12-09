
# HALO: Heat & Activity Lookout

**An embedded heat-stress monitoring and worker safety system built around the LPC1768 mbed Application Board.**

HALO (Heat & Activity Lookout) is an IoT-based prototype designed to monitor environmental heat conditions, estimate heat-stress risk, recognise worker activity, and detect potential falls or prolonged inactivity.

The system combines embedded sensing, real-time decision-making, local alerts, and remote IoT monitoring to provide an additional layer of awareness for workers in hot environments.

---

## Overview

Workers exposed to high temperatures and physically demanding activities can face increased heat-related risks. HALO combines environmental monitoring with movement-based activity assessment and worker safety features.

### Key Features

- Real-time temperature and humidity monitoring.
- Estimated Wet Bulb Globe Temperature (WBGT).
- Activity-based heat-risk assessment.
- Rule-based worker activity classification.
- Potential fall detection and worker acknowledgement.
- Prolonged inactivity monitoring.
- Manual worker check-in and SOS controls.
- Local alerts through the LCD, RGB LED, buzzer, and speaker.
- Recorded voice prompts for warning, danger, fall detection, and inactivity.
- Remote telemetry monitoring using MQTT, InfluxDB, and Grafana.
- DEMO and LIVE operating modes.
- Wi-Fi communication through the ESP-01S module.

## System Architecture

```text
                    HALO DEVICE
        ┌──────────────────────────────┐
        │           LPC1768            │
        │                              │
        │  DHT11 Temperature/Humidity  │
        │  LM75B Temperature Sensor    │
        │  MMA7660 Accelerometer       │
        │  Potentiometers              │
        │  DIP Switches                │
        │                              │
        │  Environmental Monitoring    │
        │  WBGT Estimation             │
        │  Activity Classification     │
        │  Heat-Risk Assessment        │
        │  Fall Detection              │
        │  Inactivity Monitoring       │
        │                              │
        │  LCD | RGB LED | Buzzer      │
        │  Speaker | Joystick          │
        └──────────────┬───────────────┘
                       │ UART
                       │
                ESP-01S Wi-Fi
                       │
                       ▼
                 Phone Hotspot
                       │
                       ▼
                 HiveMQ MQTT
                       │
                       ▼
                    Telegraf
                       │
                       ▼
                    InfluxDB
                       │
                       ▼
                    Grafana
                Remote Monitoring
```

The LPC1768 performs all sensor acquisition, activity classification, risk assessment, fall detection, inactivity monitoring, and local alert functions.

The ESP-01S acts as a Wi-Fi communication bridge. It receives telemetry from the LPC1768 through UART, converts the data into JSON, and publishes it to the MQTT broker.

Telegraf collects the MQTT messages and sends them to InfluxDB, where Grafana retrieves and visualises the data.

**Important:** Local monitoring and alerts continue to operate even when Wi-Fi connectivity is unavailable. Only remote telemetry transmission is affected.

---

## Hardware Components

| Component | Purpose |
|---|---|
| LPC1768 mbed Application Board | Main system controller |
| DHT11 | Temperature and humidity sensing |
| LM75B | Secondary temperature reading |
| MMA7660 | Movement and acceleration monitoring |
| ESP-01S | Wi-Fi communication |
| C12832 LCD | Local information display |
| RGB LED | Visual status and risk indication |
| Buzzer | Audible alerts |
| Onboard speaker | Recorded voice prompts |
| Joystick | Worker interaction and system controls |
| Potentiometer 1 | Workload simulation in DEMO mode |
| Potentiometer 2 | Temperature simulation in DEMO mode |
| DIP Switch 1 | Operating-mode selection |
| DIP Switch 2 | Worker check-in |

## Pin Connections

### Sensors and Peripherals

| Component | LPC1768 Connection |
|---|---|
| DHT11 data | P21 |
| I2C SDA | P28 |
| I2C SCL | P27 |
| Potentiometer 1 | P19 |
| Potentiometer 2 | P20 |
| RGB LED | P23, P24, P25 |
| Speaker | P26 |
| DIP Switch 1 | P29 |
| DIP Switch 2 | P22 |
| Joystick UP | P15 |
| Joystick DOWN | P12 |
| Joystick RIGHT | P16 |

The LM75B and MMA7660 use the onboard I2C interface. The joystick is integrated into the mbed Application Board.

Joystick LEFT and CENTRE are not used in the current configuration.

### ESP-01S UART Connections

| ESP-01S | LPC1768 |
|---|---|
| RX | P9 (TX) |
| TX | P10 (RX) |
| VCC | 3.3V |
| EN / CH_PD | 3.3V |
| GND | GND |

**Important:** The ESP-01S requires a stable 3.3V supply capable of handling its current peaks. Do not connect its power pin directly to 5V.

---

## Software and Technologies

| Technology | Role |
|---|---|
| C++ / Mbed OS | Embedded firmware |
| LPC1768 | Main system controller |
| ESP8266 firmware | Wi-Fi and MQTT communication |
| Arduino IDE | ESP-01S firmware development and uploading |
| MQTT | Telemetry messaging |
| HiveMQ | MQTT broker |
| PubSubClient | MQTT client library on ESP8266 |
| Docker Compose | Monitoring stack deployment |
| Telegraf | MQTT data collection |
| InfluxDB | Time-series data storage |
| Grafana | Dashboard and visualisation |

---

## Firmware Logic

The LPC1768 firmware is organised into four concurrent threads.

| Thread | Main Responsibility |
|---|---|
| `sensorThread()` | Sensor readings, activity classification, fall detection, inactivity monitoring, and worker controls |
| `logicThread()` | WBGT estimation, risk assessment, and trend calculation |
| `alarmThread()` | LCD updates, RGB LED, buzzer, and voice prompts |
| `commsThread()` | Sends telemetry to the ESP-01S through UART |

The threads share system information through a common state structure protected by a mutex.

### Flowchart of the Developed Code

The following flowchart represents the current LPC1768 firmware and its communication with the ESP-01S and monitoring dashboard.

```mermaid
flowchart TD
    A([Power On]) --> B[Initialise LCD, I2C, Speaker and RGB LED]
    B --> C[Start System Timer]
    C --> D[Start Four Concurrent Threads]

    D --> S1
    D --> L1
    D --> A1
    D --> C1

    subgraph SENSOR["1. sensorThread()"]
        S1[Read MMA7660 Accelerometer]
        S1 --> S2[Calculate Movement Delta]
        S2 --> S3[Update 40-Sample Activity Window]
        S3 --> S4{Window Complete?}
        S4 -->|Yes| S5[Classify REST, LIGHT or HEAVY]
        S4 -->|No| S6[Continue Monitoring]
        S5 --> S7[Check Fall Detection]
        S6 --> S7
        S7 --> S8{Impact Detected?}
        S8 -->|Yes| S9[Monitor for 2 Seconds of Stillness]
        S8 -->|No| S12
        S9 --> S10{Stillness Confirmed?}
        S10 -->|Yes| S11[Ask Worker to Check In]
        S10 -->|No| S12
        S11 --> S12[Monitor 10-Second Response Window]
        S12 --> S13{Worker Check-In?}
        S13 -->|Yes| S14[Clear Fall Question and Inactivity Alarm]
        S13 -->|No| S15{Response Timed Out?}
        S15 -->|Yes| S16[Latch Fall Alarm]
        S15 -->|No| S17[Check Inactivity]
        S14 --> S17
        S16 --> S17
        S17 --> S18{No Movement for 30 Seconds?}
        S18 -->|Yes| S19[Set Inactivity Warning]
        S18 -->|No| S20[Continue Monitoring]
        S19 --> S21{No Movement for 40 Seconds?}
        S21 -->|Yes| S22[Latch Inactivity Alarm]
        S21 -->|No| S20
        S20 --> S23[Read DHT11 and LM75B]
        S22 --> S23
        S23 --> S24{DHT11 Failed 5 Times?}
        S24 -->|Yes| S25[Use LM75B Fallback and Set Fault Flag]
        S24 -->|No| S26[Use DHT11 Readings]
        S25 --> S27[Update Shared System State]
        S26 --> S27
        S27 --> S28[Read DIP Switches and Joystick]
        S28 --> S29[Repeat Every 50 ms]
        S29 --> S1
    end

    subgraph LOGIC["2. logicThread()"]
        L1[Read Temperature, Humidity, Sunlight and Workload]
        L1 --> L2[Calculate Wet-Bulb Temperature]
        L2 --> L3[Estimate WBGT]
        L3 --> L4[Select Workload-Dependent Thresholds]
        L4 --> L5[Determine SAFE, CAUTION, WARNING or DANGER]
        L5 --> L6[Store WBGT in 60-Second History]
        L6 --> L7[Calculate WBGT Trend]
        L7 --> L8{Sufficient Data and Rising Trend?}
        L8 -->|Yes| L9[Estimate Minutes to Danger]
        L8 -->|No| L10[Set Minutes to -1]
        L9 --> L11[Update Shared System State]
        L10 --> L11
        L11 --> L12[Repeat Every 1 Second]
        L12 --> L1
    end

    subgraph ALARM["3. alarmThread()"]
        A1[Read Shared System State]
        A1 --> A2[Determine LED Status]
        A2 --> A3[Control Buzzer]
        A3 --> A4{Fall, Danger, Warning or Inactivity Event?}
        A4 -->|Yes| A5[Play Appropriate Voice Prompt]
        A4 -->|No| A6[Continue Alert Monitoring]
        A5 --> A7[Update LCD Pages]
        A6 --> A7
        A7 --> A8[Repeat Every 50 ms]
        A8 --> A1
    end

    subgraph COMM["4. commsThread()"]
        C1[Read Shared Telemetry State]
        C1 --> C2[Prepare S,seq,temp,rh,wbgt,risk,flags,mins]
        C2 --> C3[Send UART Data at 9600 Baud]
        C3 --> C4[Repeat Every 1 Second]
        C4 --> C1
    end

    C3 --> W1
    subgraph WIFI["ESP-01S and Monitoring Pipeline"]
        W1[Receive UART Telemetry]
        W1 --> W2[Convert to JSON]
        W2 --> W3[Connect to Wi-Fi Hotspot]
        W3 --> W4[Publish to HiveMQ via MQTT]
        W4 --> W5[Telegraf Subscribes to MQTT Topic]
        W5 --> W6[Write Measurements to InfluxDB]
        W6 --> W7[Grafana Visualises Telemetry]
    end
```

### 1. Environmental Monitoring

The system collects temperature and relative humidity readings using the DHT11.

The onboard LM75B provides a secondary temperature reading and acts as a fallback when the DHT11 fails repeatedly.

If the DHT11 fails five consecutive readings, the firmware uses the LM75B temperature reading and a default humidity value of 60%. A sensor fault flag is also raised.

### 2. WBGT Estimation

HALO estimates Wet Bulb Globe Temperature using temperature, humidity, and a sunlight input.

The current implementation uses:

- Stull approximation for wet-bulb temperature.
- An estimated outdoor WBGT calculation.
- A sunlight adjustment.

The calculation is:

```text
WBGT = 0.7 × Wet Bulb Temperature
     + 0.2 × (Air Temperature + 10 × Sunlight)
     + 0.1 × Air Temperature
```

The estimated WBGT is used as the input for the heat-risk assessment.

**Note:** This is an estimated WBGT value, not a certified measurement. The prototype does not include a physical black-globe thermometer.

### 3. Activity Classification

The MMA7660 accelerometer monitors movement patterns.

The firmware collects 40 movement samples, approximately two seconds of data, and calculates movement features.

A simple threshold-based decision tree classifies activity into:

- REST
- LIGHT
- HEAVY

The classification is used to select the corresponding workload category for heat-risk assessment.

This is a rule-based approach, not a trained machine-learning model.

### 4. Heat-Stress Risk Assessment

The system evaluates estimated WBGT against workload-dependent thresholds.

Four risk levels are used:

| Risk Value | Level |
|---|---|
| 0 | SAFE |
| 1 | CAUTION |
| 2 | WARNING |
| 3 | DANGER |

Heavier workloads use lower heat thresholds because physical exertion increases heat stress.

The thresholds are based on reference equations and prototype adjustments. They require further validation before real-world occupational use.

### 5. WBGT Trend Monitoring

The system stores the estimated WBGT in a rolling 60-second history.

A linear trend calculation estimates whether WBGT is increasing and, if so, how long it may take to reach the danger threshold.

- The history is updated once per second.
- At least 10 samples are required before trend calculation.
- A rising trend is used to estimate minutes to danger.
- `mins = -1` indicates that no rising trend is currently available.
- `mins = 0` indicates that the danger threshold has already been reached.

This is a simple trend-based estimation, not a guarantee of future conditions.

### 6. Fall Detection

The accelerometer monitors sudden movement followed by stillness.

The current logic:

1. Detects a sudden movement impact.
2. Checks whether the device remains still for approximately two seconds.
3. Displays a fall confirmation question.
4. Gives the worker 10 seconds to respond.
5. If there is no response, a fall alarm is latched.

The worker can acknowledge the fall question using a check-in action.

### 7. Inactivity Monitoring

HALO monitors prolonged periods without detected movement.

| Duration | Behaviour |
|---|---|
| 30 seconds | Inactivity warning |
| 40 seconds | Inactivity alarm |

A worker check-in clears the inactivity warning and inactivity alarm.

These timings are prototype demonstration settings and should be calibrated before real-world deployment.

### 8. Local Alerts and Voice Prompts

HALO provides local feedback through:

- LCD messages and sensor readings.
- RGB LED status indication.
- Buzzer alarms.
- Recorded voice prompts through the onboard speaker.

Voice prompts are triggered for events including:

- Fall confirmation question.
- Warning-level heat risk.
- Danger-level heat risk.
- Inactivity and worker check-in.

The RGB LED also changes according to the current system status.

---

## Operating Modes

HALO supports two operating modes controlled by DIP Switch 1.

| Mode | DIP SW1 | Behaviour |
|---|---|---|
| DEMO | ON | Uses potentiometers to simulate environmental temperature and workload |
| LIVE | OFF | Uses actual sensor readings and movement-based activity estimation |

### DEMO Mode

DEMO mode allows the system to be demonstrated without manually changing environmental conditions.

- Potentiometer 2 controls simulated air temperature from approximately 25°C to 45°C.
- Potentiometer 1 adjusts workload.
- Relative humidity is fixed at 60%.
- Sunlight input is fixed at 0.3.

### LIVE Mode

LIVE mode uses the connected sensors.

- DHT11 provides temperature and humidity.
- LM75B provides secondary temperature readings.
- Potentiometer 2 adjusts the sunlight input.
- Accelerometer readings are used to estimate activity.

---

## Joystick and DIP Switch Controls

### Joystick Controls

| Control | Function |
|---|---|
| UP, short press | Worker check-in and fall-question acknowledgement |
| UP, hold for 2 seconds | Trigger SOS |
| DOWN, hold for 1 second | Clear latched alarms |
| RIGHT | Cycle through LCD pages |

### DIP Switch Controls

| Control | Function |
|---|---|
| DIP SW1 ON | Enable DEMO mode |
| DIP SW1 OFF | Enable LIVE mode |
| DIP SW2, flip either way | Worker check-in |

**Important behaviour:**

- A check-in answers the fall question and clears the inactivity warning and inactivity alarm.
- A check-in does not trigger SOS.
- A fall alarm and SOS remain latched until joystick DOWN is held for one second.
- Joystick DOWN acknowledges and clears all currently latched alarms.

---

## LCD Pages

The LCD has four pages, navigated using joystick RIGHT.

| Page | Information |
|---|---|
| HOME | WBGT, risk level, temperature, humidity, estimated minutes to danger |
| WORKER | Activity classification, fall prompt, status flags, inactivity status |
| SENSORS | DHT11 status, LM75B temperature, warning threshold |
| SYSTEM | ESP-01S Wi-Fi status, sequence number, joystick inputs, DIP switch states |

A fall question or active alarm can also appear on the LCD's last line.

---

## ESP-01S Wi-Fi and MQTT Communication

The ESP-01S is a Wi-Fi module that acts as a communication bridge between the LPC1768 and the MQTT monitoring system.

### ESP-01S Setup

The ESP-01S is a bare Wi-Fi module without a USB connector. It is programmed from a laptop using a USB-to-serial adapter.

The firmware is developed using the Arduino IDE with:

- ESP8266 board package.
- Generic ESP8266 Module board selection.
- PubSubClient library.

During programming, the ESP-01S is connected to the USB-to-serial adapter using a 3.3V supply.

| ESP-01S | USB-to-Serial Adapter |
|---|---|
| VCC | 3.3V |
| EN / CH_PD | 3.3V |
| GND | GND |
| RX | TX |
| TX | RX |

Two push buttons are used:

- GPIO0 to GND for flash mode.
- RST to GND for resetting the module.

To enter flash mode, hold GPIO0 low, briefly press reset, and then release GPIO0. Upload the ESP8266 firmware.

After uploading, reset the module without holding GPIO0. The serial monitor at 9600 baud should report Wi-Fi and MQTT connection status.

Once programmed, remove the USB-to-serial adapter and connect the ESP-01S to the LPC1768.

### Data Flow

1. Once per second, the LPC1768 sends a telemetry line through UART at 9600 baud.
2. The ESP-01S receives the line.
3. The ESP converts the telemetry into JSON.
4. The ESP publishes the JSON message to HiveMQ over the phone hotspot.
5. Telegraf subscribes to the MQTT topic.
6. Telegraf writes the measurements into InfluxDB.
7. Grafana retrieves the measurements and displays the dashboard.

All sensing, risk calculations, and local alerts run on the LPC1768. The ESP-01S only handles communication.

### ESP-01S LED Indicators

| LED Behaviour | Meaning |
|---|---|
| Fast blinking | Searching for Wi-Fi |
| Short blink every 3 seconds | Wi-Fi connected, MQTT broker not reached |
| Steady ON | Connected to MQTT |
| Brief OFF blink | A telemetry reading was sent |

---

## MQTT Telemetry

The LPC1768 sends the following UART data format to the ESP-01S:

```text
S,seq,temp,rh,wbgt,risk,flags,mins
```

The ESP-01S converts this data into JSON and publishes it to HiveMQ.

**Broker:** `broker.hivemq.com`  
**Port:** `1883`  
**Public repository topic placeholder:** `hsg/<your-private-topic>/telemetry`

The actual topic must match in both the ESP-01S firmware and the Telegraf configuration.

### Example JSON Payload

```json
{
  "seq": 1745,
  "temp": 28.8,
  "rh": 85,
  "wbgt": 29.3,
  "risk": 1,
  "flags": 0,
  "mins": -1
}
```

### Telemetry Fields

| Field | Description |
|---|---|
| `seq` | Incrementing telemetry sequence number |
| `temp` | Air temperature in °C |
| `rh` | Relative humidity in percent |
| `wbgt` | Estimated WBGT in °C |
| `risk` | Heat-risk level |
| `flags` | Combined system status flags |
| `mins` | Estimated minutes to danger |

### Risk Values

| Value | Meaning |
|---|---|
| 0 | SAFE |
| 1 | CAUTION |
| 2 | WARNING |
| 3 | DANGER |

### Status Flags

The `flags` field is a sum of active status values.

| Flag Value | Meaning |
|---|---|
| 1 | SOS |
| 2 | Fall alarm |
| 4 | No movement / inactivity alarm |
| 8 | Sensor fault |

For example:

- `0` means no active flags.
- `1` means SOS.
- `2` means fall alarm.
- `3` means SOS and fall alarm.
- `8` means sensor fault.
- `12` means inactivity alarm and sensor fault.

`mins = -1` means no rising WBGT trend is currently available.

---

## Dashboard and Data Pipeline

The monitoring stack uses Docker Compose to run the data pipeline.

```text
LPC1768
   |
   | UART
   v
ESP-01S
   |
   | Wi-Fi / MQTT
   v
HiveMQ
   |
   v
Telegraf
   |
   v
InfluxDB
   |
   v
Grafana
```

### Starting the Monitoring Stack

Navigate to the directory containing `docker-compose.yml`.

Start the containers:

```bash
docker compose up -d
```

Check running containers:

```bash
docker compose ps
```

View Telegraf logs:

```bash
docker compose logs -f telegraf
```

Stop the stack:

```bash
docker compose down
```

This stops the containers without deleting persistent database volumes.

### Grafana Dashboard

Open the Grafana address configured in your Docker Compose file.

The current development setup uses:

```text
http://localhost:3001
```

Check `docker compose ps` if the port differs.

---

## Getting Started

### Requirements

- LPC1768 mbed Application Board.
- DHT11 sensor.
- ESP-01S Wi-Fi module.
- MMA7660 accelerometer.
- Onboard LM75B temperature sensor.
- Required peripherals and connections.
- USB-to-serial adapter for initial ESP-01S programming.
- Mbed-compatible development environment.
- Arduino IDE with ESP8266 board support.
- PubSubClient library.
- Docker Desktop with Docker Compose.
- Laptop and 2.4 GHz Wi-Fi hotspot.
- Internet access for MQTT communication.

### Setup

1. Connect the sensors and peripherals to the LPC1768 according to the pin connection table.
2. Program the ESP-01S using the USB-to-serial adapter.
3. Configure the hotspot credentials, MQTT broker, and topic in the ESP-01S firmware.
4. Connect the ESP-01S to the LPC1768 UART.
5. Configure the matching MQTT topic in Telegraf.
6. Build and flash the LPC1768 firmware.
7. Enable the phone hotspot.
8. Start the monitoring stack using `docker compose up -d`.
9. Open Grafana and verify that telemetry is being received.
10. Select DEMO or LIVE mode using DIP Switch 1.

---

## Demo Walkthrough

### Before Starting

- Ensure the phone hotspot is enabled and operating on 2.4 GHz.
- Power the LPC1768.
- Set DIP SW1 and DIP SW2 to OFF.
- Start the Docker monitoring stack.
- Check that the three containers are running.
- Open Grafana at `http://localhost:3001`.

Keep the board moving occasionally during the demonstration to avoid triggering the inactivity warning unintentionally.

### Demonstration Sequence

| Step | Demonstration | Expected Result |
|---|---|---|
| 1 | Power on the LPC1768 | LCD displays the startup title, followed by HOME |
| 2 | Establish Wi-Fi and MQTT connection | ESP-01S connects and telemetry appears in Grafana |
| 3 | Press joystick RIGHT | LCD cycles through HOME, WORKER, SENSORS, and SYSTEM |
| 4 | Breathe near the DHT11 | Temperature and humidity readings may increase |
| 5 | Move the board | Activity classification responds to movement |
| 6 | Enable DEMO mode | LCD displays DEMO |
| 7 | Adjust potentiometers | Simulated temperature and workload change |
| 8 | Leave the board still | Inactivity warning appears after approximately 30 seconds |
| 9 | Flip DIP SW2 | Check-in clears the inactivity warning and alarm |
| 10 | Simulate a fall | Fall question appears after impact followed by stillness |
| 11 | Do not acknowledge the fall question | Fall alarm activates after 10 seconds |
| 12 | Hold joystick UP for 2 seconds | SOS alarm activates |
| 13 | Hold joystick DOWN for 1 second | Latched alarms clear |
| 14 | Disconnect the hotspot | Remote telemetry stops while local monitoring continues |
| 15 | Restore the hotspot | ESP-01S reconnects and remote telemetry resumes |

---

## Limitations and Future Improvements

HALO is an academic prototype and is not a certified occupational safety device.

### Current Limitations

- WBGT is estimated without a physical black-globe sensor.
- Activity classification uses basic threshold-based rules.
- Fall detection relies on accelerometer thresholds and stillness.
- Inactivity timings are demonstration-oriented.
- Risk thresholds require further validation against recognised occupational heat-stress guidelines.
- Wi-Fi availability affects remote telemetry, although local monitoring and alerts continue on the LPC1768.
- The ESP-01S and public MQTT broker are not intended for secure production deployment.

### Future Improvements

- Integrate a physical WBGT sensor.
- Improve activity classification using more advanced algorithms.
- Calibrate fall detection using real movement datasets.
- Add worker identification and individual monitoring.
- Improve remote alert delivery and notification mechanisms.
- Implement secure MQTT communication and authentication.
- Validate the system against established occupational heat-stress standards.

## Security and Repository Notes

The MQTT broker used in the prototype is publicly accessible. Do not publish personal hotspot credentials or private network information.

Before committing the ESP-01S firmware:

- Replace the actual hotspot SSID with a placeholder.
- Replace the actual hotspot password with a placeholder.
- Use a private MQTT topic placeholder in the public README.
- Keep actual credentials in a local configuration file excluded by `.gitignore`.
- Do not commit passwords, API keys, or private credentials.

Example configuration:

```cpp
const char* WIFI_SSID = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* MQTT_BROKER = "broker.hivemq.com";
const int MQTT_PORT = 1883;
const char* MQTT_TOPIC = "hsg/YOUR_PRIVATE_TOPIC/telemetry";
```

Use the same actual MQTT topic in the ESP-01S firmware and Telegraf configuration.

## Disclaimer

HALO is developed for educational and prototype demonstration purposes. Its estimated WBGT, activity classification, and alert thresholds are not substitutes for certified occupational heat-stress monitoring equipment, professional risk assessments, or emergency response services.

---

**HALO: Heat & Activity Lookout**

*Keeping an eye on heat. Looking out for workers.*
