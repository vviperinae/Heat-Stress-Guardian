// esp-01s bridge: reads S lines from the lpc and publishes them as json over mqtt (wifi uplink)
// the lpc only sends lines here while its ethernet uplink is down, so this is the backup path
// led on the esp: fast blink = looking for wifi, short on-blink every 3 s = wifi ok but no broker,
// steady on = connected, short off-blink = reading sent
// every second the esp also tells the lpc "W,1" (wifi and broker up) or "W,0"
// board: Generic ESP8266 Module, flash size 1 MB, library: PubSubClient by Nick O'Leary
#include <ESP8266WiFi.h>
#include <PubSubClient.h>

const char *WIFI_NAME = "your-hotspot-name"; // 2.4 GHz only
const char *WIFI_PASS = "your-hotspot-password";
const char *BROKER = "broker.hivemq.com";
const int BROKER_PORT = 1883;
const char *TOPIC = "hsg/HI-ME-x7k29q/telemetry"; // same topic as the lpc and the docker .env
const int LED_PIN = 2;

WiFiClient wifiClient;
PubSubClient mqtt(wifiClient);
String line = "";
unsigned long lastTry = 0;
unsigned long lastStatus = 0;

void ledOn()
{
    digitalWrite(LED_PIN, LOW);
}

void ledOff()
{
    digitalWrite(LED_PIN, HIGH);
}

void connectWifi()
{
    unsigned long start = millis();

    WiFi.mode(WIFI_STA);
    WiFi.setSleepMode(WIFI_NONE_SLEEP);
    WiFi.begin(WIFI_NAME, WIFI_PASS);

    while (WiFi.status() != WL_CONNECTED)
    {
        ledOn();
        delay(100);
        ledOff();
        delay(100);

        // start the attempt again every 20 seconds
        if (millis() - start > 20000)
        {
            WiFi.disconnect();
            delay(500);
            WiFi.begin(WIFI_NAME, WIFI_PASS);
            start = millis();
        }
    }
    Serial.print("wifi ok ");
    Serial.println(WiFi.localIP());
}

bool connectMqtt()
{
    String id = "hsg-esp-" + String(ESP.getChipId(), HEX);

    if (mqtt.connect(id.c_str()))
    {
        Serial.println("mqtt ok");
        ledOn();
        return true;
    }
    Serial.print("mqtt failed, state ");
    Serial.println(mqtt.state());
    return false;
}

// turn "S,seq,temp10,rh,wbgt10,risk,flags,mins,act,demo,ask" into json and publish
void handleLine(String s)
{
    long v[10];
    int count = 0;
    int start = 2;
    char json[260];

    if (!s.startsWith("S,"))
    {
        return;
    }

    for (int i = 2; i <= (int)s.length(); i++)
    {
        if (i == (int)s.length() || s.charAt(i) == ',')
        {
            if (count < 10)
            {
                v[count] = s.substring(start, i).toInt();
                count++;
            }
            start = i + 1;
        }
    }

    if (count < 10)
    {
        return;
    }

    // flags: 1 sos, 2 fall alarm, 4 no movement, 8 sensor fault
    snprintf(json, sizeof(json),
             R"({"seq":%ld,"temp":%ld.%ld,"rh":%ld,"wbgt":%ld.%ld,"risk":%ld,"flags":%ld,"mins":%ld,"act":%ld,"demo":%ld,"ask":%ld,"sos":%ld,"fall":%ld,"inact":%ld,"fault":%ld,"via":2})",
             v[0], v[1] / 10, v[1] % 10, v[2], v[3] / 10, v[3] % 10, v[4], v[5], v[6], v[7], v[8], v[9],
             v[5] & 1, (v[5] >> 1) & 1, (v[5] >> 2) & 1, (v[5] >> 3) & 1);

    if (mqtt.connected())
    {
        if (mqtt.publish(TOPIC, json))
        {
            ledOff();
            delay(30);
            ledOn();
        }
    }
}

void setup()
{
    pinMode(LED_PIN, OUTPUT);
    ledOff();
    Serial.begin(9600);
    mqtt.setServer(BROKER, BROKER_PORT);
    mqtt.setBufferSize(384);
    mqtt.setSocketTimeout(4);
    connectWifi();
}

void loop()
{
    char c = 0;

    if (WiFi.status() != WL_CONNECTED)
    {
        ledOff();
        connectWifi();
    }

    if (!mqtt.connected())
    {
        // one short blink per attempt, every 3 seconds
        if (millis() - lastTry > 3000)
        {
            lastTry = millis();
            ledOff();
            if (!connectMqtt())
            {
                ledOn();
                delay(150);
                ledOff();
            }
        }
    }
    else
    {
        mqtt.loop();
    }

    // tell the lpc whether this uplink is usable
    if (millis() - lastStatus > 1000)
    {
        lastStatus = millis();
        Serial.print("W,");
        Serial.println(mqtt.connected() ? 1 : 0);
    }

    while (Serial.available())
    {
        c = Serial.read();
        if (c == '\n')
        {
            line.trim();
            handleLine(line);
            line = "";
        }
        else if (c != '\r')
        {
            if (line.length() < 80)
            {
                line += c;
            }
        }
    }
}
