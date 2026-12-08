
# HALO: Heat & Activity Lookout

**An embedded worker safety and heat-stress monitoring system built around the LPC1768 mbed Application Board.**

HALO (Heat & Activity Lookout) is an IoT-based prototype designed to monitor environmental heat conditions, estimate heat-stress risk, recognise worker activity, and detect potential falls or prolonged inactivity.

Combining embedded sensing, real-time decision-making, and remote monitoring, HALO aims to provide an additional layer of awareness and protection for workers in hot environments.

---

## Overview

Workers exposed to high temperatures and physically demanding activities can face increased heat-related risks. HALO addresses this by combining environmental monitoring with movement-based activity assessment and worker safety alerts.

**Key Features**

- Real-time temperature and humidity monitoring.
- Estimated Wet Bulb Globe Temperature (WBGT).
- Activity-based heat-risk assessment.
- Rule-based worker activity classification.
- Potential fall detection.
- Prolonged inactivity monitoring.
- Manual worker check-in and SOS controls.
- Local alerts through the LCD, RGB LED, and buzzer.
- Remote telemetry monitoring using MQTT, InfluxDB, and Grafana.
- DEMO and LIVE operating modes.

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
        │                              │
        │  Heat-Risk Assessment        │
        │  Activity Classification     │
        │  Fall Detection              │
        │  Inactivity Monitoring       │
        │                              │
        │  LCD | RGB LED | Buzzer      │
        │          Joystick            │
        └──────────────┬───────────────┘
                       │
             Ethernet / ESP-01S Wi-Fi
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

The LPC1768 handles sensor acquisition, risk assessment, worker activity monitoring, and local alerts. Telemetry is transmitted to the MQTT broker and processed by the monitoring stack for visualisation.

Ethernet is configured as the primary network path, with the ESP-01S intended as a Wi-Fi alternative.

## Hardware Components

| Component | Purpose |
|---|---|
| LPC1768 mbed Application Board | Main controller |
| DHT11 | Temperature and humidity sensing |
| LM75B | Secondary temperature reading |
| MMA7660 | Movement and acceleration monitoring |
| ESP-01S | Wi-Fi communication |
| Ethernet interface | Primary network communication |
| C12832 LCD | Local information display |
| RGB LED | Visual status and risk indication |
| Buzzer | Audible alerts |
| Joystick | Worker interaction and system controls |
| Potentiometers | DEMO-mode environmental and workload simulation |
| DIP switch | Operating-mode selection |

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
| DIP Switch 1 | P29 |

The LM75B and MMA7660 use the onboard I2C interface. The joystick is integrated into the mbed Application Board.

### ESP-01S UART Connections

| ESP-01S | LPC1768 |
|---|---|
| RX | P9 (TX) |
| TX | P10 (RX) |
| VCC | 3.3V |
| EN / CH_PD | 3.3V |
| GND | GND |

**Important:** The ESP-01S requires a stable 3.3V supply capable of handling its current peaks. Do not connect its power pin directly to 5V.

## Software and Technologies

| Technology | Role |
|---|---|
| C++ / Mbed OS | Embedded firmware |
| LPC1768 | Main system controller |
| ESP-01S | Wi-Fi communication |
| MQTT | Telemetry messaging |
| HiveMQ | MQTT broker |
| Docker Compose | Monitoring stack deployment |
| Telegraf | MQTT data collection |
| InfluxDB | Time-series data storage |
| Grafana | Dashboard and visualisation |

## System Functionality

### 1. Environmental Monitoring

HALO collects temperature and relative humidity readings using the DHT11. The onboard LM75B provides a secondary temperature reading and can be used as a fallback when the primary sensor fails.

### 2. WBGT Estimation

HALO estimates Wet Bulb Globe Temperature (WBGT) using temperature, humidity, and a sunlight input.

The current implementation uses:

- Stull approximation for wet-bulb temperature.
- A calculated WBGT value.
- Sunlight adjustment.

The estimated value is used as an input to the heat-risk assessment.

**Note:** This is an estimated WBGT value, not a certified measurement. The prototype does not include a physical black-globe thermometer.

### 3. Activity Classification

The MMA7660 accelerometer monitors worker movement patterns.

A rule-based classification method estimates three activity levels:

- Rest
- Light activity
- Heavy activity

The estimated activity level is incorporated into the heat-risk assessment.

This is a threshold-based approach rather than a trained machine-learning model.

### 4. Heat-Stress Risk Assessment

The system evaluates the estimated WBGT against activity-dependent thresholds and assigns a risk level.

The system can identify:

- Normal conditions.
- Caution conditions.
- Warning conditions.
- Danger conditions.

Risk information is displayed locally and included in transmitted telemetry.

### 5. Trend Monitoring

A rolling history of temperature readings is used to estimate the direction of temperature change.

When sufficient trend data is available, the system can estimate the time remaining before a danger threshold is reached.

This is a simple trend-based estimation, not a medical prediction or guarantee of future conditions.

### 6. Fall Detection

The accelerometer monitors sudden movement and subsequent stillness.

When a possible fall is detected, HALO prompts the worker to respond. If there is no acknowledgement within the response period, a fall alarm is triggered.

### 7. Inactivity Monitoring

HALO monitors prolonged periods without detected movement.

- Inactivity warning after approximately 30 seconds.
- Inactivity alarm after approximately 40 seconds.

These timings are prototype demonstration settings and should be calibrated before real-world deployment.

### 8. Local Alerts and Worker Interaction

HALO provides local feedback through:

- LCD messages and sensor readings.
- RGB LED status indication.
- Buzzer alarms.
- Joystick-based worker interaction.

Workers can acknowledge prompts, trigger SOS, clear alarms, and navigate the LCD pages.

## Operating Modes

HALO supports two operating modes controlled by DIP Switch 1.

| Mode | DIP SW1 | Behaviour |
|---|---|---|
| DEMO | ON | Uses potentiometers to simulate environmental temperature and workload |
| LIVE | OFF | Uses actual sensor readings and movement-based activity estimation |

### DEMO Mode

DEMO mode allows the system to be demonstrated without manually changing the surrounding environmental conditions.

- Potentiometer 2 controls simulated air temperature, approximately 25–45°C.
- Potentiometer 1 adjusts workload.
- Relative humidity is set to a demonstration value.
- Sunlight input is fixed.

### LIVE Mode

LIVE mode uses the connected sensors.

- DHT11 provides temperature and humidity.
- LM75B provides secondary temperature readings.
- Potentiometer 2 adjusts the sunlight input.
- Accelerometer readings are used to estimate activity.

## Joystick Controls

The onboard joystick provides the following controls:

| Control | Function |
|---|---|
| UP, short press | Worker check-in and fall-prompt acknowledgement |
| UP, hold for 2 seconds | Trigger SOS |
| DOWN, hold for 1 second | Clear alarms |
| RIGHT | Cycle through LCD pages |

The LEFT and CENTRE directions are not used in the current demonstration configuration.

## MQTT Telemetry

HALO publishes telemetry through MQTT.

**Broker:** `broker.hivemq.com`  
**Port:** `1883`  
**Topic:** `hsg/HALO/telemetry`

Example telemetry:

```json
{
  "seq": 1745,
  "temp": 28.8,
  "rh": 85,
  "wbgt": 29.3,
  "risk": 1,
  "flags": 0
}
```

The payload contains environmental readings, estimated WBGT, risk information, and system status flags. Exact fields depend on the firmware version.

## Dashboard and Data Pipeline

The monitoring stack uses Docker Compose to run the data pipeline.

1. The LPC1768 sends telemetry through the active network connection.
2. HiveMQ receives the MQTT messages.
3. Telegraf subscribes to the MQTT topic and processes incoming telemetry.
4. InfluxDB stores the data as time-series measurements.
5. Grafana visualises the collected data.

### Starting the Monitoring Stack

Navigate to the directory containing `docker-compose.yml`:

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

## Project Structure

Suggested GitHub repository structure:

```text
HALO/
│
├── firmware/
│   └── main.cpp
│
├── esp8266/
│   └── esp_wifi_firmware.ino
│
├── dashboard-stack/
│   ├── docker-compose.yml
│   ├── telegraf/
│   │   └── telegraf.conf
│   ├── influxdb/
│   └── grafana/
│
├── docs/
│   ├── hardware-connections.md
│   ├── halo-system-architecture.png
│   ├── halo-prototype.jpg
│   └── demo-guide.md
│
├── .gitignore
└── README.md
```

Adjust the filenames and folders to match the actual files included in the repository. The ESP-01S firmware is separate from the LPC1768 firmware.

## Getting Started

### Requirements

- LPC1768 mbed Application Board.
- Required sensors and peripherals.
- ESP-01S module and suitable 3.3V power supply.
- Mbed-compatible development environment.
- Firmware source files.
- Docker Desktop with Docker Compose.
- Internet access for MQTT communication.

### Setup

1. Connect the sensors and peripherals to the LPC1768 according to the pin connection table.
2. Connect the ESP-01S to the LPC1768 UART and provide a stable 3.3V supply.
3. Configure network credentials in the ESP-01S firmware.
4. Configure the MQTT broker and topic consistently across the device and monitoring stack.
5. Build and flash the LPC1768 firmware.
6. Start the monitoring stack using `docker compose up -d`.
7. Open Grafana and verify that telemetry is being received.
8. Select DEMO or LIVE mode using DIP Switch 1.

## Demo Guide

A typical demonstration can follow this sequence:

1. **System startup:** Show the LCD, sensor readings, and system status.
2. **Dashboard:** Demonstrate incoming MQTT telemetry and live visualisation.
3. **Heat-risk simulation:** Enable DEMO mode and adjust the potentiometers to change simulated conditions and workload.
4. **Activity monitoring:** Demonstrate how movement affects activity classification.
5. **Fall detection:** Simulate sudden movement followed by stillness and demonstrate the acknowledgement prompt.
6. **Worker interaction:** Use the joystick to check in, trigger SOS, clear alarms, and navigate LCD pages.
7. **Remote monitoring:** Show the collected data in Grafana.

## Limitations and Future Improvements

HALO is an academic prototype and is not a certified occupational safety device.

**Current Limitations**

- WBGT is estimated without a physical black-globe sensor.
- Activity classification uses basic threshold-based rules.
- Fall detection relies on accelerometer thresholds and stillness.
- Inactivity timings are demonstration-oriented.
- Risk thresholds require further validation against recognised occupational heat-stress guidelines.
- Network availability affects remote telemetry, although local monitoring and alerts are handled by the LPC1768.

**Future Improvements**

- Integrate a physical WBGT sensor.
- Improve activity classification using more advanced algorithms.
- Calibrate fall detection using real movement datasets.
- Add worker identification and individual monitoring.
- Improve alert delivery and remote notification mechanisms.
- Validate the system against established occupational heat-stress standards.

## Disclaimer

HALO is developed for educational and prototype demonstration purposes. Its estimated WBGT, activity classification, and alert thresholds are not substitutes for certified occupational heat-stress monitoring equipment, professional risk assessments, or emergency response services.

---

**HALO: Heat & Activity Lookout**

*Keeping an eye on heat. Looking out for workers.*
