
// ============================================================
// HEAT STRESS GUARDIAN (HI-ME)
// LPC1768 + mbed Application Board
//
// Uplink:
//   Ethernet = primary MQTT connection
//   ESP-01S  = Wi-Fi backup
//
// No Arduino is used.
// ============================================================

// Pick how the readings leave the board.
// 1,1 = Ethernet main, ESP-01S Wi-Fi backup.
// 0,1 = Wi-Fi only.
// 1,0 = Ethernet only.
#define USE_WIFI 1
#define USE_ETHERNET 1

#include "mbed.h"
#include "C12832A1Z.h"

#if USE_ETHERNET
#include "EthernetInterface.h"
#endif

#include "voice_data.h"
#include <cmath>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

using namespace std::chrono_literals;

// ------------------------------------------------------------
// CONFIGURATION
// ------------------------------------------------------------

const bool LED_ACTIVE_LOW = true;

const char *BROKER_HOST = "broker.hivemq.com";
const int BROKER_PORT = 1883;
const char *MQTT_TOPIC = "hsg/HI-ME-x7k29q/telemetry";
const char *CLIENT_ID = "hsg-lpc1";

const int INACTIVE_WARN_MS = 30000;
const int INACTIVE_SOS_MS = 40000;

const int WINDOW = 60;
const int FEATURE_WINDOW = 40;
const int FALL_CONFIRM_MS = 10000;

const int THRESHOLD_RAISE_X10 = 10;

const int CAUTION_X10[3] = {
    281 + THRESHOLD_RAISE_X10,
    250 + THRESHOLD_RAISE_X10,
    230 + THRESHOLD_RAISE_X10
};

const int WARN_X10[3] = {
    308 + THRESHOLD_RAISE_X10,
    282 + THRESHOLD_RAISE_X10,
    266 + THRESHOLD_RAISE_X10
};

const int DANGER_MARGIN_X10 = 20;
const int START_PAGE = 0;

// ------------------------------------------------------------
// HARDWARE PINS
// ------------------------------------------------------------

C12832A1Z lcd(p5, p7, p6, p8, p11);

I2C i2c(p28, p27);

AnalogIn pot1(p19);
AnalogIn pot2(p20);

PwmOut ledR(p23);
PwmOut ledG(p24);
PwmOut ledB(p25);

PwmOut speaker(p26);

// DIP SW1: ON = DEMO, OFF = LIVE
DigitalIn demoSwitch(p29, PullUp);

// Application Board joystick:
// UP    = check-in / answer fall question / hold 2s for SOS
// DOWN  = hold 1s to clear alarms
// RIGHT = next LCD page
//
// Do not press LEFT or CENTRE because those pins are not used here.
const bool JOY_ACTIVE_HIGH = true;

DigitalIn joyUp(p15);
DigitalIn joyDown(p12);
DigitalIn joyRight(p16);

// DHT11 data pin
DigitalInOut dhtPin(p21);

// ESP-01S UART
#if USE_WIFI
BufferedSerial esp(p9, p10, 9600);
#endif

#if USE_ETHERNET
EthernetInterface eth;
#endif

// ------------------------------------------------------------
// TIMERS AND VOICE
// ------------------------------------------------------------

Timer sysTimer;
Ticker voiceTicker;

const uint8_t * volatile voicePtr = 0;
volatile int voiceLeft = 0;
volatile bool voiceBusy = false;

const bool SOUND_ON = true;
const float BEEP_VOLUME = 0.04f;
const float VOICE_GAIN = 0.002f;

const int LM75_ADDR = 0x48 << 1;
const int ACC_ADDR = 0x4C << 1;

// ------------------------------------------------------------
// SHARED SYSTEM STATE
// ------------------------------------------------------------

struct State
{
    int tempX10;
    int rh;
    int wbgtX10;
    int risk;
    int latched;

    bool fault;

    int mins;

    float sun;
    float workload;

    int warnX10;

    bool demo;
    bool inactiveWarn;
    bool ackFlag;

    bool netOk;

    int act;
    bool fallAsk;

    int seq;
    int via;
    bool wifiOk;

    int page;

    bool dhtOk;
    int lmX10;

    bool joyOk;
    int joyRaw;
};

State st = {
    250, 60, 0, 0, 0,
    false,
    -1,
    0.0f, 0.0f,
    300,
    false, false, false,
    false,
    0, false,
    0, 0, false,
    START_PAGE,
    false, 250,
    false, 0
};

Mutex stMutex;

// ------------------------------------------------------------
// TEMPERATURE SENSOR: LM75B
// ------------------------------------------------------------

int readTempTenths()
{
    char reg = 0x00;
    char data[2] = {0, 0};

    i2c.write(LM75_ADDR, &reg, 1, true);
    i2c.read(LM75_ADDR, data, 2);

    int raw =
        (((unsigned char)data[0] << 8) |
        (unsigned char)data[1]) >> 5;

    if (raw & 0x400)
    {
        raw -= 2048;
    }

    return (raw * 125) / 100;
}

// ------------------------------------------------------------
// ACCELEROMETER: MMA7660
// ------------------------------------------------------------

int readAxis(int axis)
{
    char reg = (char)axis;
    char data = 0;

    i2c.write(ACC_ADDR, &reg, 1, true);
    i2c.read(ACC_ADDR, &data, 1);

    int value = data & 0x3F;

    if (value > 31)
    {
        value -= 64;
    }

    return value;
}

// ------------------------------------------------------------
// JOYSTICK
// ------------------------------------------------------------

bool joyHit(DigitalIn &pin)
{
    return (pin.read() == 1) == JOY_ACTIVE_HIGH;
}

// ------------------------------------------------------------
// DHT11
// ------------------------------------------------------------

int waitLevel(int level, int timeoutUs)
{
    Timer t;
    t.start();

    while (dhtPin.read() != level)
    {
        if ((int)t.elapsed_time().count() > timeoutUs)
        {
            return -1;
        }
    }

    return (int)t.elapsed_time().count();
}

bool readDht11(int &tempX10, int &rh)
{
    unsigned char data[5] = {0, 0, 0, 0, 0};

    // Start signal
    dhtPin.output();
    dhtPin.write(0);

    ThisThread::sleep_for(20ms);

    dhtPin.write(1);
    wait_us(30);

    dhtPin.input();
    dhtPin.mode(PullUp);

    {
        CriticalSectionLock lock;

        if (waitLevel(0, 100) < 0) return false;
        if (waitLevel(1, 120) < 0) return false;
        if (waitLevel(0, 120) < 0) return false;

        for (int i = 0; i < 40; i++)
        {
            if (waitLevel(1, 100) < 0)
            {
                return false;
            }

            int width = waitLevel(0, 120);

            if (width < 0)
            {
                return false;
            }

            data[i / 8] <<= 1;

            if (width > 45)
            {
                data[i / 8] |= 1;
            }
        }
    }

    dhtPin.output();
    dhtPin.write(1);

    int sum =
        (data[0] + data[1] + data[2] + data[3]) & 0xFF;

    if (sum != data[4])
    {
        return false;
    }

    rh = data[0];
    tempX10 = data[2] * 10 + (data[3] % 10);

    return true;
}

// ------------------------------------------------------------
// WBGT WET-BULB ESTIMATE
// ------------------------------------------------------------

float wetBulb(float t, float rh)
{
    float tw =
        t * atanf(0.151977f * sqrtf(rh + 8.313659f));

    tw += atanf(t + rh);
    tw -= atanf(rh - 1.676331f);

    tw +=
        0.00391838f *
        powf(rh, 1.5f) *
        atanf(0.023101f * rh);

    tw -= 4.686035f;

    return tw;
}

// ------------------------------------------------------------
// MOVEMENT CLASSIFICATION
// ------------------------------------------------------------

int classifyActivity(int meanX10, int maxDelta, int stillPct)
{
    if (stillPct >= 80 && meanX10 < 35)
    {
        return 0; // REST
    }

    if (meanX10 < 100 && maxDelta < 25)
    {
        return 1; // LIGHT
    }

    return 2; // HEAVY
}

// ------------------------------------------------------------
// VOICE PLAYBACK
// ------------------------------------------------------------

void voiceTick()
{
    if (voiceLeft > 0)
    {
        float duty =
            0.5f + ((int)(*voicePtr) - 128) * VOICE_GAIN;

        speaker.write(duty);

        voicePtr++;
        voiceLeft--;
    }
    else
    {
        speaker.write(0.0f);
        voiceTicker.detach();
        voiceBusy = false;
    }
}

void startVoice(int id)
{
    if (!SOUND_ON ||
        voiceBusy ||
        id < 0 ||
        id >= VOICE_COUNT)
    {
        return;
    }

    voicePtr = voice_table[id];
    voiceLeft = voice_length[id];

    speaker.period_us(16);

    voiceBusy = true;
    voiceTicker.attach(&voiceTick, 125us);
}

// ------------------------------------------------------------
// SENSOR THREAD
// ------------------------------------------------------------

void sensorThread()
{
    int ax = 0, ay = 0, az = 0;
    int px = 0, py = 0, pz = 0;

    int delta = 0;

    int winCount = 0;
    int winSum = 0;
    int winMax = 0;
    int winStill = 0;

    int meanX10 = 0;
    int stillPct = 0;
    int act = 0;

    int loops = 0;

    int pressMs = 0;
    int inactMs = 0;

    int stillMs = 0;
    int sinceImpactMs = 0;

    bool fallPending = false;
    bool fallAsk = false;

    int askMs = 0;

    bool ack = false;
    bool pressed = false;

    int dhtT = 250;
    int dhtH = 60;
    int lmT = 250;

    int dhtFail = 0;

    bool dhtOk = false;
    bool demo = false;
    bool fault = false;

    int tempX10 = 250;
    int rh = 60;

    bool joyOk = false;
    bool rightNow = false;
    bool rightPrev = false;

    int downMs = 0;

    // Configure joystick polarity
    if (JOY_ACTIVE_HIGH)
    {
        joyUp.mode(PullDown);
        joyDown.mode(PullDown);
        joyRight.mode(PullDown);
    }
    else
    {
        joyUp.mode(PullUp);
        joyDown.mode(PullUp);
        joyRight.mode(PullUp);
    }

    ThisThread::sleep_for(50ms);

    // Check that joystick inputs are released at startup
    joyOk = !(
        joyHit(joyUp) ||
        joyHit(joyDown) ||
        joyHit(joyRight)
    );

    stMutex.lock();
    st.joyOk = joyOk;
    stMutex.unlock();

    // Wake accelerometer
    char wake[2] = {0x07, 0x01};
    i2c.write(ACC_ADDR, wake, 2);

    px = readAxis(0);
    py = readAxis(1);
    pz = readAxis(2);

    while (true)
    {
        // Read accelerometer
        ax = readAxis(0);
        ay = readAxis(1);
        az = readAxis(2);

        delta =
            abs(ax - px) +
            abs(ay - py) +
            abs(az - pz);

        px = ax;
        py = ay;
        pz = az;

        // Movement feature window: 40 samples = 2 seconds
        winSum += delta;

        if (delta > winMax)
        {
            winMax = delta;
        }

        if (delta < 4)
        {
            winStill++;
        }

        winCount++;

        if (winCount >= FEATURE_WINDOW)
        {
            meanX10 = (winSum * 10) / winCount;
            stillPct = (winStill * 100) / winCount;

            act = classifyActivity(
                meanX10,
                winMax,
                stillPct
            );

            stMutex.lock();
            st.act = act;
            stMutex.unlock();

            winCount = 0;
            winSum = 0;
            winMax = 0;
            winStill = 0;
        }

        // Alarm clearing request from joystick DOWN
        stMutex.lock();

        ack = st.ackFlag;
        st.ackFlag = false;

        if (ack)
        {
            st.latched = 0;
            st.inactiveWarn = false;
            st.fallAsk = false;
        }

        stMutex.unlock();

        if (ack)
        {
            inactMs = 0;
            fallPending = false;
            fallAsk = false;
            stillMs = 0;
        }

        // ----------------------------------------------------
        // FALL DETECTION
        // Hard impact followed by 2 seconds of stillness
        // ----------------------------------------------------

        if (delta > 30)
        {
            fallPending = true;
            stillMs = 0;
            sinceImpactMs = 0;
        }

        if (fallPending)
        {
            sinceImpactMs += 50;

            if (delta < 4)
            {
                stillMs += 50;
            }
            else
            {
                stillMs = 0;
            }

            if (stillMs >= 2000)
            {
                fallAsk = true;
                askMs = 0;

                stMutex.lock();
                st.fallAsk = true;
                stMutex.unlock();

                fallPending = false;
            }

            if (sinceImpactMs > 6000)
            {
                fallPending = false;
            }
        }

        // Worker has 10 seconds to answer
        if (fallAsk)
        {
            askMs += 50;

            if (askMs >= FALL_CONFIRM_MS)
            {
                fallAsk = false;

                stMutex.lock();
                st.fallAsk = false;
                st.latched |= 2;
                stMutex.unlock();
            }
        }

        // ----------------------------------------------------
        // JOYSTICK UP
        // Short press = check-in / answer fall question
        // Hold 2 seconds = SOS
        // ----------------------------------------------------

        pressed = joyOk && joyHit(joyUp);

        if (pressed)
        {
            pressMs += 50;

            if (pressMs == 2000)
            {
                stMutex.lock();
                st.latched |= 1;
                stMutex.unlock();
            }
        }
        else
        {
            if (pressMs > 0 && pressMs < 2000)
            {
                // Check-in resets inactivity.
                // It also answers the fall question.
                // It does NOT clear existing latched alarms.
                inactMs = 0;

                fallAsk = false;

                stMutex.lock();
                st.inactiveWarn = false;
                st.fallAsk = false;
                stMutex.unlock();
            }

            pressMs = 0;
        }

        // Store raw joystick levels for SYSTEM page
        stMutex.lock();

        st.joyRaw =
            (joyUp.read() ? 1 : 0) |
            (joyDown.read() ? 2 : 0) |
            (joyRight.read() ? 4 : 0);

        stMutex.unlock();

        // ----------------------------------------------------
        // JOYSTICK DOWN
        // Hold for 1 second to clear alarms
        // ----------------------------------------------------

        if (joyOk && joyHit(joyDown))
        {
            downMs += 50;

            if (downMs == 1000)
            {
                stMutex.lock();
                st.ackFlag = true;
                stMutex.unlock();
            }
        }
        else
        {
            downMs = 0;
        }

        // ----------------------------------------------------
        // JOYSTICK RIGHT
        // Change LCD page
        // ----------------------------------------------------

        rightNow = joyOk && joyHit(joyRight);

        if (rightNow && !rightPrev)
        {
            stMutex.lock();
            st.page = (st.page + 1) % 4;
            stMutex.unlock();
        }

        rightPrev = rightNow;

        // ----------------------------------------------------
        // INACTIVITY DETECTION
        // ----------------------------------------------------

        if (delta < 4)
        {
            inactMs += 50;
        }
        else
        {
            inactMs = 0;

            stMutex.lock();
            st.inactiveWarn = false;
            stMutex.unlock();
        }

        if (inactMs >= INACTIVE_WARN_MS)
        {
            stMutex.lock();
            st.inactiveWarn = true;
            stMutex.unlock();
        }

        if (inactMs >= INACTIVE_SOS_MS)
        {
            stMutex.lock();
            st.latched |= 4;
            stMutex.unlock();
        }

        // ----------------------------------------------------
        // TEMPERATURE AND HUMIDITY
        // Read approximately once per second
        // ----------------------------------------------------

        if (loops % 20 == 0 && !voiceBusy)
        {
            dhtOk = readDht11(dhtT, dhtH);

            lmT = readTempTenths();

            demo = (demoSwitch.read() == 0);

            if (dhtOk)
            {
                dhtFail = 0;
                tempX10 = dhtT;
                rh = dhtH;
            }
            else
            {
                dhtFail++;
            }

            fault = false;

            if (dhtFail >= 5)
            {
                // Fall back to the board's LM75B sensor
                fault = true;
                tempX10 = lmT;
                rh = 60;
            }

            if (dhtOk && abs(dhtT - lmT) > 60)
            {
                fault = true;
            }

            // DEMO mode: pot 2 simulates air temperature
            if (demo)
            {
                tempX10 =
                    250 + (int)(pot2.read() * 200.0f);

                rh = 60;
                fault = false;
            }

            stMutex.lock();

            st.tempX10 = tempX10;
            st.rh = rh;
            st.fault = fault;
            st.demo = demo;

            st.dhtOk = dhtOk;
            st.lmX10 = lmT;

            if (demo)
            {
                st.sun = 0.3f;
                st.workload = pot1.read();
            }
            else
            {
                st.sun = pot2.read();
                st.workload = act * 0.5f;
            }

            stMutex.unlock();
        }

        loops++;

        ThisThread::sleep_for(50ms);
    }
}

// ------------------------------------------------------------
// LOGIC THREAD
// WBGT, RISK AND DANGER PREDICTION
// ------------------------------------------------------------

void logicThread()
{
    float ring[WINDOW];

    int idx = 0;
    int count = 0;

    while (true)
    {
        int tempX10;
        int rh;
        int warn;
        float sun;
        float workload;

        stMutex.lock();

        tempX10 = st.tempX10;
        rh = st.rh;
        sun = st.sun;
        workload = st.workload;
        warn = st.warnX10;

        stMutex.unlock();

        float tc = tempX10 / 10.0f;

        float rhf = (float)rh;

        if (rhf < 5.0f) rhf = 5.0f;
        if (rhf > 99.0f) rhf = 99.0f;

        float tw = wetBulb(tc, rhf);

        // Estimated outdoor WBGT
        float wbgt =
            0.7f * tw +
            0.2f * (tc + 10.0f * sun) +
            0.1f * tc;

        int effX10 = (int)(wbgt * 10.0f);

        // Select workload class
        int cls = 0;

        if (workload > 0.75f)
        {
            cls = 2;
        }
        else if (workload > 0.25f)
        {
            cls = 1;
        }

        int shift = warn - 300;

        int caution = CAUTION_X10[cls] + shift;
        int warnLimit = WARN_X10[cls] + shift;
        int danger = warnLimit + DANGER_MARGIN_X10;

        int risk = 0;

        if (effX10 >= caution) risk = 1;
        if (effX10 >= warnLimit) risk = 2;
        if (effX10 >= danger) risk = 3;

        // Keep the last 60 seconds of WBGT values
        ring[idx] = wbgt;

        idx = (idx + 1) % WINDOW;

        if (count < WINDOW)
        {
            count++;
        }

        // ----------------------------------------------------
        // PREDICT MINUTES TO DANGER
        // Linear trend over the available 60-second window
        // ----------------------------------------------------

        int mins = -1;

        if (count >= 10)
        {
            float sumT = 0.0f;
            float sumY = 0.0f;
            float sumTY = 0.0f;
            float sumTT = 0.0f;

            int start = (idx - count + WINDOW) % WINDOW;

            for (int i = 0; i < count; i++)
            {
                int pos = (start + i) % WINDOW;

                float y = ring[pos];
                float t = (float)i;

                sumT += t;
                sumY += y;
                sumTY += t * y;
                sumTT += t * t;
            }

            float den =
                count * sumTT - sumT * sumT;

            float slope = 0.0f;

            if (den > 0.0f)
            {
                slope =
                    (count * sumTY - sumT * sumY) / den;
            }

            if (effX10 >= danger)
            {
                mins = 0;
            }
            else if (slope > 0.005f)
            {
                float secs =
                    (danger / 10.0f - wbgt) / slope;

                mins = (int)(secs / 60.0f) + 1;

                if (mins > 99)
                {
                    mins = 99;
                }
            }
        }

        stMutex.lock();

        st.wbgtX10 = effX10;
        st.risk = risk;
        st.mins = mins;

        stMutex.unlock();

        ThisThread::sleep_for(1s);
    }
}

// ------------------------------------------------------------
// LED AND BUZZER
// ------------------------------------------------------------

void setLed(float r, float g, float b)
{
    if (LED_ACTIVE_LOW)
    {
        r = 1.0f - r;
        g = 1.0f - g;
        b = 1.0f - b;
    }

    ledR = r;
    ledG = g;
    ledB = b;
}

void beep(float freq)
{
    if (!SOUND_ON || voiceBusy)
    {
        return;
    }

    speaker.period(1.0f / freq);
    speaker = BEEP_VOLUME;
}

void quiet()
{
    if (voiceBusy)
    {
        return;
    }

    speaker = 0.0f;
}

// ------------------------------------------------------------
// LCD
// ------------------------------------------------------------

void lcdLine(int y, const char *text)
{
    lcd.locate(0, y);
    lcd.printf("%-21.21s", text);
}

// ------------------------------------------------------------
// ALARM AND LCD THREAD
// ------------------------------------------------------------

void alarmThread()
{
    const char *names[4] = {
        "SAFE",
        "CAUTION",
        "WARNING",
        "DANGER"
    };

    const char *actNames[3] = {
        "REST",
        "LIGHT",
        "HEAVY"
    };

    const char *pageNames[4] = {
        "HOME",
        "WORKER",
        "SENSORS",
        "SYSTEM"
    };

    const char *via[3] = {
        "--",
        "ETH",
        "WIFI"
    };

    char row[32];

    int tick = 0;

    bool prevFallAsk = false;
    bool prevInactive = false;

    int prevRisk = 0;

    uint32_t lastVoiceMs = 0;

    while (true)
    {
        int tempX10;
        int rh;
        int wbgtX10;
        int risk;
        int latched;
        int mins;
        int act;
        int uplink;
        int page;
        int lmX10;
        int joyRaw;
        int seq;
        int warnX10;

        bool fault;
        bool demo;
        bool inactiveWarn;
        bool fallAsk;
        bool netOk;
        bool wifiOk;
        bool joyOk;

        stMutex.lock();

        tempX10 = st.tempX10;
        rh = st.rh;
        wbgtX10 = st.wbgtX10;
        risk = st.risk;
        latched = st.latched;

        fault = st.fault;
        mins = st.mins;

        demo = st.demo;
        inactiveWarn = st.inactiveWarn;
        act = st.act;
        fallAsk = st.fallAsk;

        uplink = st.via;
        page = st.page;

        lmX10 = st.lmX10;

        netOk = st.netOk;
        wifiOk = st.wifiOk;

        joyOk = st.joyOk;
        joyRaw = st.joyRaw;

        seq = st.seq;
        warnX10 = st.warnX10;

        stMutex.unlock();

        int flags = latched;

        if (fault)
        {
            flags |= 8;
        }

        bool urgent =
            ((latched & 7) != 0) ||
            (risk == 3);

        // ----------------------------------------------------
        // LED AND BUZZER STATUS
        // ----------------------------------------------------

        if (fallAsk)
        {
            if ((tick / 5) % 2 == 0)
            {
                setLed(0.0f, 0.0f, 1.0f);
            }
            else
            {
                setLed(0.0f, 0.0f, 0.0f);
            }

            quiet();
        }
        else if (urgent)
        {
            if ((tick / 5) % 2 == 0)
            {
                setLed(1.0f, 0.0f, 0.0f);
            }
            else
            {
                setLed(0.0f, 0.0f, 0.0f);
            }

            if ((tick % 20) < 5)
            {
                beep(1500.0f);
            }
            else
            {
                quiet();
            }
        }
        else if (inactiveWarn)
        {
            setLed(0.4f, 0.0f, 0.4f);

            if (tick % 40 < 2)
            {
                beep(2000.0f);
            }
            else
            {
                quiet();
            }
        }
        else if (risk == 2)
        {
            setLed(0.5f, 0.12f, 0.0f);

            if (tick % 40 < 3)
            {
                beep(1000.0f);
            }
            else
            {
                quiet();
            }
        }
        else if (risk == 1)
        {
            setLed(0.4f, 0.3f, 0.0f);
            quiet();
        }
        else
        {
            setLed(0.0f, 0.3f, 0.0f);
            quiet();
        }

        // ----------------------------------------------------
        // VOICE PROMPTS
        // ----------------------------------------------------

        uint32_t nowMs =
            (uint32_t)
            std::chrono::duration_cast<std::chrono::milliseconds>(
                sysTimer.elapsed_time()
            ).count();

        if (!voiceBusy)
        {
            if (fallAsk &&
                (!prevFallAsk ||
                 (nowMs - lastVoiceMs) > 6000))
            {
                startVoice(VOICE_FALL);
                lastVoiceMs = nowMs;
            }
            else if (risk == 3 &&
                     (prevRisk != 3 ||
                      (nowMs - lastVoiceMs) > 12000))
            {
                startVoice(VOICE_DANGER);
                lastVoiceMs = nowMs;
            }
            else if (risk == 2 && prevRisk < 2)
            {
                startVoice(VOICE_WARNING);
                lastVoiceMs = nowMs;
            }
            else if (inactiveWarn &&
                     (!prevInactive ||
                      (nowMs - lastVoiceMs) > 8000))
            {
                startVoice(VOICE_CHECKIN);
                lastVoiceMs = nowMs;
            }
        }

        prevFallAsk = fallAsk;
        prevInactive = inactiveWarn;
        prevRisk = risk;

        // ----------------------------------------------------
        // LCD REFRESH
        // ----------------------------------------------------

        if (tick % 10 == 0)
        {
            const char *mode = demo ? "DEMO" : "LIVE";

            if (risk < 0 || risk > 3) risk = 0;
            if (act < 0 || act > 2) act = 0;
            if (uplink < 0 || uplink > 2) uplink = 0;
            if (page < 0 || page > 3) page = 0;

            snprintf(
                row,
                sizeof(row),
                "%s %d/4 %s %s",
                pageNames[page],
                page + 1,
                mode,
                via[uplink]
            );

            lcdLine(0, row);

            if (page == 0)
            {
                snprintf(
                    row,
                    sizeof(row),
                    "WBGT %d.%dC %s",
                    wbgtX10 / 10,
                    wbgtX10 % 10,
                    names[risk]
                );

                lcdLine(8, row);

                snprintf(
                    row,
                    sizeof(row),
                    "T%d.%dC RH %d%%",
                    tempX10 / 10,
                    tempX10 % 10,
                    rh
                );

                lcdLine(16, row);

                if (mins < 0)
                {
                    snprintf(row, sizeof(row), "Danger in: --");
                }
                else
                {
                    snprintf(
                        row,
                        sizeof(row),
                        "Danger in: %d min",
                        mins
                    );
                }

                lcdLine(24, row);
            }
            else if (page == 1)
            {
                snprintf(
                    row,
                    sizeof(row),
                    "Activity: %s",
                    actNames[act]
                );

                lcdLine(8, row);

                if (fallAsk)
                {
                    snprintf(row, sizeof(row), "FALL? push joy UP");
                }
                else
                {
                    snprintf(row, sizeof(row), "Fall: no prompt");
                }

                lcdLine(16, row);

                snprintf(
                    row,
                    sizeof(row),
                    "Flags:%d Inact:%s",
                    flags,
                    inactiveWarn ? "YES" : "NO"
                );

                lcdLine(24, row);
            }
            else if (page == 2)
            {
                snprintf(
                    row,
                    sizeof(row),
                    "DHT11: %s",
                    fault ? "FAULT (LM75)" : "OK"
                );

                lcdLine(8, row);

                snprintf(
                    row,
                    sizeof(row),
                    "LM75 %d.%dC",
                    lmX10 / 10,
                    lmX10 % 10
                );

                lcdLine(16, row);

                snprintf(
                    row,
                    sizeof(row),
                    "Warn limit %d.%d",
                    warnX10 / 10,
                    warnX10 % 10
                );

                lcdLine(24, row);
            }
            else
            {
                snprintf(
                    row,
                    sizeof(row),
                    "ETH:%s WIFI:%s",
                    netOk ? "ok" : "--",
                    wifiOk ? "ok" : "--"
                );

                lcdLine(8, row);

                snprintf(
                    row,
                    sizeof(row),
                    "Joy %s U%d D%d R%d",
                    joyOk ? "ok" : "OFF",
                    joyRaw & 1,
                    (joyRaw >> 1) & 1,
                    (joyRaw >> 2) & 1
                );

                lcdLine(16, row);

                snprintf(
                    row,
                    sizeof(row),
                    "Seq %d",
                    seq
                );

                lcdLine(24, row);
            }

            // Show active question or alarm on the last LCD line
            if (fallAsk)
            {
                lcdLine(24, "FALL? push joy UP");
            }
            else if ((latched & 7) != 0)
            {
                snprintf(
                    row,
                    sizeof(row),
                    "ALARM %d hold DOWN",
                    latched & 7
                );

                lcdLine(24, row);
            }
        }

        tick++;

        ThisThread::sleep_for(50ms);
    }
}

// ------------------------------------------------------------
// ESP-01S / ETHERNET TELEMETRY
// ------------------------------------------------------------

void commsThread()
{
#if USE_WIFI
    char ebuf[32];
    int eidx = 0;

    int espWifi = 0;
    int espAgeMs = 100000;
#endif

    char out[96];

    int seq = 0;
    int loops = 0;

    while (true)
    {
#if USE_WIFI
        // ESP sends W,1 when Wi-Fi and MQTT are connected.
        // ESP sends W,0 otherwise.
        char c;

        while (esp.readable())
        {
            esp.read(&c, 1);

            if (c == '\n')
            {
                ebuf[eidx] = '\0';
                eidx = 0;

                if (ebuf[0] == 'W' && ebuf[1] == ',')
                {
                    espWifi = atoi(&ebuf[2]);
                    espAgeMs = 0;
                }
            }
            else if (c != '\r')
            {
                if (eidx < 30)
                {
                    ebuf[eidx++] = c;
                }
            }
        }

        if (espAgeMs < 100000)
        {
            espAgeMs += 20;
        }
#endif

        // Send a telemetry line once per second
        if (loops % 50 == 0)
        {
            int tempX10;
            int rh;
            int wbgtX10;
            int risk;
            int flags;
            int mins;
            int act;
            int demo;
            int ask;

            bool ethOk;

            stMutex.lock();

            tempX10 = st.tempX10;
            rh = st.rh;
            wbgtX10 = st.wbgtX10;
            risk = st.risk;

            flags = st.latched;

            if (st.fault)
            {
                flags |= 8;
            }

            mins = st.mins;
            act = st.act;
            demo = st.demo ? 1 : 0;
            ask = st.fallAsk ? 1 : 0;

            ethOk = st.netOk;

            stMutex.unlock();

            bool wifiOk = false;

#if USE_WIFI
            wifiOk =
                (espWifi == 1) &&
                (espAgeMs < 3000);
#endif

            int uplink = 0;

            if (ethOk)
            {
                uplink = 1;
            }
            else if (wifiOk)
            {
                uplink = 2;
            }

            seq++;

            stMutex.lock();

            st.seq = seq;
            st.via = uplink;
            st.wifiOk = wifiOk;

            stMutex.unlock();

            int len = snprintf(
                out,
                sizeof(out),
                "S,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n",
                seq,
                tempX10,
                rh,
                wbgtX10,
                risk,
                flags,
                mins,
                act,
                demo,
                ask
            );

#if USE_WIFI
            // Ethernet is primary.
            // Send telemetry to ESP only when Ethernet is unavailable.
            if (!USE_ETHERNET || !ethOk)
            {
                esp.write(out, len);
            }
#endif
        }

        loops++;

        ThisThread::sleep_for(20ms);
    }
}

// ------------------------------------------------------------
// ETHERNET MQTT IMPLEMENTATION
// ------------------------------------------------------------

#if USE_ETHERNET

int putLength(unsigned char *dst, int len)
{
    int n = 0;

    do
    {
        int digit = len % 128;

        len /= 128;

        if (len > 0)
        {
            digit |= 0x80;
        }

        dst[n++] = (unsigned char)digit;

    } while (len > 0);

    return n;
}

int putString(unsigned char *dst, const char *text)
{
    int n = (int)strlen(text);

    dst[0] = (unsigned char)(n >> 8);
    dst[1] = (unsigned char)(n & 0xFF);

    memcpy(&dst[2], text, n);

    return n + 2;
}

bool mqttPublish(
    SocketAddress &addr,
    const char *topic,
    const char *payload
)
{
    TCPSocket sock;

    unsigned char pkt[320];

    unsigned char ack[4] = {0, 0, 0, 0};

    const unsigned char head[10] = {
        0x00, 0x04, 'M', 'Q', 'T', 'T',
        0x04, 0x02, 0x00, 0x3C
    };

    const unsigned char bye[2] = {
        0xE0, 0x00
    };

    int topicLen = (int)strlen(topic);
    int payloadLen = (int)strlen(payload);

    int bodyLen = 0;
    int pos = 0;
    int got = 0;

    bool ok = false;

    if (2 + topicLen + payloadLen + 4 > (int)sizeof(pkt))
    {
        return false;
    }

    if (sock.open(&eth) != 0)
    {
        return false;
    }

    sock.set_timeout(3000);

    if (sock.connect(addr) == 0)
    {
        // MQTT CONNECT packet
        bodyLen = 10 + 2 + (int)strlen(CLIENT_ID);

        pos = 0;

        pkt[pos++] = 0x10;

        pos += putLength(&pkt[pos], bodyLen);

        memcpy(&pkt[pos], head, 10);
        pos += 10;

        pos += putString(&pkt[pos], CLIENT_ID);

        if (sock.send(pkt, pos) > 0)
        {
            got = sock.recv(ack, 4);

            if (got >= 4 &&
                ack[0] == 0x20 &&
                ack[3] == 0x00)
            {
                // MQTT PUBLISH packet
                bodyLen = 2 + topicLen + payloadLen;

                pos = 0;

                pkt[pos++] = 0x30;

                pos += putLength(&pkt[pos], bodyLen);

                pos += putString(&pkt[pos], topic);

                memcpy(&pkt[pos], payload, payloadLen);
                pos += payloadLen;

                if (sock.send(pkt, pos) > 0)
                {
                    ok = true;
                }

                sock.send(bye, 2);
            }
        }
    }

    sock.close();

    return ok;
}

// Ethernet MQTT network thread
void netThread()
{
    SocketAddress addr;

    char json[240];

    bool connected = false;
    bool resolved = false;

    int fails = 0;

    while (true)
    {
        if (!connected)
        {
            if (eth.connect() == 0)
            {
                connected = true;
            }
            else
            {
                stMutex.lock();
                st.netOk = false;
                stMutex.unlock();

                ThisThread::sleep_for(5s);
                continue;
            }
        }

        if (!resolved)
        {
            if (eth.gethostbyname(BROKER_HOST, &addr) == 0)
            {
                addr.set_port(BROKER_PORT);
                resolved = true;
            }
            else
            {
                ThisThread::sleep_for(5s);
                continue;
            }
        }

        int tempX10;
        int rh;
        int wbgtX10;
        int risk;
        int flags;
        int mins;
        int act;
        int demo;
        int ask;
        int seq;

        stMutex.lock();

        tempX10 = st.tempX10;
        rh = st.rh;
        wbgtX10 = st.wbgtX10;
        risk = st.risk;

        flags = st.latched;

        if (st.fault)
        {
            flags |= 8;
        }

        mins = st.mins;
        act = st.act;
        demo = st.demo ? 1 : 0;
        ask = st.fallAsk ? 1 : 0;
        seq = st.seq;

        stMutex.unlock();

        snprintf(
            json,
            sizeof(json),
            "{\"seq\":%d,"
            "\"temp\":%d.%d,"
            "\"rh\":%d,"
            "\"wbgt\":%d.%d,"
            "\"risk\":%d,"
            "\"flags\":%d,"
            "\"mins\":%d,"
            "\"act\":%d,"
            "\"demo\":%d,"
            "\"ask\":%d,"
            "\"sos\":%d,"
            "\"fall\":%d,"
            "\"inact\":%d,"
            "\"fault\":%d,"
            "\"via\":1}",
            seq,
            tempX10 / 10,
            tempX10 % 10,
            rh,
            wbgtX10 / 10,
            wbgtX10 % 10,
            risk,
            flags,
            mins,
            act,
            demo,
            ask,
            flags & 1,
            (flags >> 1) & 1,
            (flags >> 2) & 1,
            (flags >> 3) & 1
        );

        if (mqttPublish(addr, MQTT_TOPIC, json))
        {
            fails = 0;

            stMutex.lock();
            st.netOk = true;
            stMutex.unlock();
        }
        else
        {
            fails++;

            stMutex.lock();
            st.netOk = false;
            stMutex.unlock();

            if (fails >= 3)
            {
                eth.disconnect();

                connected = false;
                resolved = false;

                fails = 0;
            }
        }

        ThisThread::sleep_for(1000ms);
    }
}

#endif

// ------------------------------------------------------------
// THREADS
// ------------------------------------------------------------

Thread sensorT(osPriorityNormal, 3072);
Thread logicT(osPriorityNormal, 3072);
Thread alarmT(osPriorityAboveNormal, 4096);
Thread commsT(osPriorityNormal, 3072);

#if USE_ETHERNET
Thread netT(osPriorityBelowNormal, 4096);
#endif

// ------------------------------------------------------------
// MAIN
// ------------------------------------------------------------

int main()
{
    sysTimer.start();

    i2c.frequency(100000);

    speaker = 0.0f;

    setLed(0.0f, 0.0f, 0.0f);

    lcd.cls();

    lcd.locate(0, 0);
    lcd.printf("Heat Stress Guardian");

    ThisThread::sleep_for(1s);

    sensorT.start(sensorThread);
    logicT.start(logicThread);
    alarmT.start(alarmThread);
    commsT.start(commsThread);

#if USE_ETHERNET
    netT.start(netThread);
#endif

    while (true)
    {
        ThisThread::sleep_for(1s);
    }
}
