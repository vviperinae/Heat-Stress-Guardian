// arduino supervisor console for the heat stress guardian
// wiring: arduino D2 <- lpc p13 (lpc tx), arduino D3 -> lpc p14 (lpc rx), GND to GND
// open the serial monitor at 115200 baud, newline on
// commands: k = clear the alarms on the unit, w 30.5 = set the warning limit shift (20.0 to 40.0), h = help
// no data for 3 s prints LINK LOST and the led on pin 13 blinks fast
#include <SoftwareSerial.h>

SoftwareSerial lpc(2, 3); // rx, tx

const int LED_PIN = 13;
const unsigned long LINK_TIMEOUT_MS = 3000;

char buf[72];
byte bufLen = 0;
char cmd[24];
byte cmdLen = 0;

unsigned long lastRx = 0;
unsigned long lastLostPrint = 0;
bool gotAny = false;
bool linkLost = false;

long lastRisk = -1;
long lastFlags = -1;
long lastAsk = -1;
int ledMode = 0; // 0 off, 1 steady, 2 slow blink (alarm), 3 fast blink (link lost)

const char *riskName(long r)
{
    if (r == 0) return "SAFE";
    if (r == 1) return "CAUTION";
    if (r == 2) return "WARNING";
    return "DANGER";
}

const char *actName(long a)
{
    if (a == 0) return "REST";
    if (a == 1) return "LIGHT";
    return "HEAVY";
}

void printFlags(long f)
{
    if (f == 0)
    {
        Serial.print(F("none"));
        return;
    }
    if (f & 1) Serial.print(F("SOS "));
    if (f & 2) Serial.print(F("FALL "));
    if (f & 4) Serial.print(F("NO-MOVEMENT "));
    if (f & 8) Serial.print(F("SENSOR-FAULT "));
}

// S,seq,temp10,rh,wbgt10,risk,flags,mins,act,demo,ask
void handleStatus(char *s)
{
    long v[10];
    int count = 0;
    char *tok = strtok(s + 2, ",");

    while (tok != NULL && count < 10)
    {
        v[count] = atol(tok);
        count++;
        tok = strtok(NULL, ",");
    }
    if (count < 10)
    {
        return;
    }

    lastRx = millis();
    gotAny = true;
    if (linkLost)
    {
        linkLost = false;
        Serial.println(F("*** LINK RESTORED ***"));
    }

    Serial.print(F("#"));
    Serial.print(v[0]);
    Serial.print(F("  T "));
    Serial.print(v[1] / 10);
    Serial.print('.');
    Serial.print(v[1] % 10);
    Serial.print(F("C  RH "));
    Serial.print(v[2]);
    Serial.print(F("%  WBGT "));
    Serial.print(v[3] / 10);
    Serial.print('.');
    Serial.print(v[3] % 10);
    Serial.print(F("C  "));
    Serial.print(riskName(v[4]));
    Serial.print(F("  danger in "));
    if (v[6] < 0)
    {
        Serial.print(F("--"));
    }
    else
    {
        Serial.print(v[6]);
        Serial.print(F(" min"));
    }
    Serial.print(F("  activity "));
    Serial.print(actName(v[7]));
    Serial.print(F("  "));
    Serial.print(v[8] ? F("DEMO") : F("LIVE"));
    Serial.print(F("  alarms: "));
    printFlags(v[5]);
    if (v[9])
    {
        Serial.print(F(" FALL-QUESTION"));
    }
    Serial.println();

    if (v[4] != lastRisk || v[5] != lastFlags || v[9] != lastAsk)
    {
        if (v[5] != 0 || v[4] >= 2 || v[9])
        {
            Serial.print(F("!!! ALERT: "));
            Serial.print(riskName(v[4]));
            Serial.print(F(" / "));
            printFlags(v[5]);
            if (v[9])
            {
                Serial.print(F(" worker is being asked after a fall"));
            }
            Serial.println();
        }
        lastRisk = v[4];
        lastFlags = v[5];
        lastAsk = v[9];
    }

    if (v[5] & 7 || v[4] == 3)
    {
        ledMode = 2;
    }
    else if (v[4] == 2 || v[9])
    {
        ledMode = 1;
    }
    else
    {
        ledMode = 0;
    }
}

void handleCommand(char *s)
{
    if (s[0] == 'k' || s[0] == 'K')
    {
        lpc.print("K\n");
        Serial.println(F("sent: clear alarms"));
    }
    else if (s[0] == 'w' || s[0] == 'W')
    {
        float f = atof(s + 1);
        int x10 = (int)(f * 10.0 + 0.5);
        if (x10 < 200 || x10 > 400)
        {
            Serial.println(F("limit must be between 20.0 and 40.0"));
            return;
        }
        lpc.print("C,");
        lpc.print(x10);
        lpc.print("\n");
        Serial.print(F("sent: warning limit "));
        Serial.println(f, 1);
    }
    else
    {
        Serial.println(F("commands: k = clear alarms, w 30.5 = warning limit shift, h = help"));
    }
}

void setup()
{
    pinMode(LED_PIN, OUTPUT);
    Serial.begin(115200);
    lpc.begin(9600);
    Serial.println(F("heat stress guardian console, waiting for the unit"));
    lastRx = millis();
}

void loop()
{
    unsigned long now = millis();
    char c = 0;

    // lines from the lpc
    while (lpc.available())
    {
        c = lpc.read();
        if (c == '\n')
        {
            buf[bufLen] = '\0';
            bufLen = 0;
            if (buf[0] == 'S' && buf[1] == ',')
            {
                handleStatus(buf);
            }
        }
        else if (c != '\r')
        {
            if (bufLen < sizeof(buf) - 1)
            {
                buf[bufLen] = c;
                bufLen++;
            }
        }
    }

    // commands typed in the serial monitor
    while (Serial.available())
    {
        c = Serial.read();
        if (c == '\n')
        {
            cmd[cmdLen] = '\0';
            cmdLen = 0;
            handleCommand(cmd);
        }
        else if (c != '\r')
        {
            if (cmdLen < sizeof(cmd) - 1)
            {
                cmd[cmdLen] = c;
                cmdLen++;
            }
        }
    }

    // link supervision: the unit sends one line per second
    if (gotAny && now - lastRx > LINK_TIMEOUT_MS)
    {
        if (!linkLost)
        {
            linkLost = true;
            lastLostPrint = 0;
        }
        if (now - lastLostPrint > 2000)
        {
            lastLostPrint = now;
            Serial.print(F("*** LINK LOST: no data from the unit for "));
            Serial.print((now - lastRx) / 1000);
            Serial.println(F(" s ***"));
        }
        ledMode = 3;
    }

    if (ledMode == 0)
    {
        digitalWrite(LED_PIN, LOW);
    }
    else if (ledMode == 1)
    {
        digitalWrite(LED_PIN, HIGH);
    }
    else if (ledMode == 2)
    {
        digitalWrite(LED_PIN, (now / 400) % 2 ? HIGH : LOW);
    }
    else
    {
        digitalWrite(LED_PIN, (now / 80) % 2 ? HIGH : LOW);
    }
}
