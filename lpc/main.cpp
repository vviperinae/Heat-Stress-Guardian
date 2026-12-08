// pick how the readings leave the board
// both 1: ethernet is the main uplink, the esp-01s wifi takes over while ethernet is down
// set USE_ETHERNET 0 if the lab lan is not available (wifi only), USE_WIFI 0 for ethernet only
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

// set to false if the rgb led colours look inverted
const bool LED_ACTIVE_LOW = true;

// cloud settings: pick your own long random topic, the broker is public
// the same topic must go in laptop/docker/telegraf.conf
// BROKER_HOST can also be an ip address (for example a mosquitto broker on the laptop)
const char *BROKER_HOST = "broker.hivemq.com";
const int BROKER_PORT = 1883;
const char *MQTT_TOPIC = "hsg/HI-ME-x7k29q/telemetry";
const char *CLIENT_ID = "hsg-lpc1";

const int INACTIVE_WARN_MS = 30000;
const int INACTIVE_SOS_MS = 40000;
const int WINDOW = 60;

// wbgt limits in tenths of a degree for continuous work, from the niosh 2016 equations
// alert limit (unacclimatized) = 59.9 - 14.1 log10(M), exposure limit (acclimatized) = 56.7 - 11.5 log10(M)
// class 0 uses 180 W, class 1 uses 300 W, class 2 uses 415 W (osha and acgih workload categories)
// +1.0 c on top of the niosh numbers so the demo does not sit in caution at room temperature
const int THRESHOLD_RAISE_X10 = 10;
const int CAUTION_X10[3] = {281 + THRESHOLD_RAISE_X10, 250 + THRESHOLD_RAISE_X10, 230 + THRESHOLD_RAISE_X10};
const int WARN_X10[3] = {308 + THRESHOLD_RAISE_X10, 282 + THRESHOLD_RAISE_X10, 266 + THRESHOLD_RAISE_X10};
// lcd page shown at power on: 0 home, 1 worker, 2 sensors, 3 system (raw joystick levels)
const int START_PAGE = 0;
const int DANGER_MARGIN_X10 = 20;
const int FEATURE_WINDOW = 40;
const int FALL_CONFIRM_MS = 10000;

C12832A1Z lcd(p5, p7, p6, p8, p11);
I2C i2c(p28, p27);
AnalogIn pot1(p19);
AnalogIn pot2(p20);
PwmOut ledR(p23);
PwmOut ledG(p24);
PwmOut ledB(p25);
PwmOut speaker(p26);
DigitalIn checkIn(p22, PullUp);
DigitalIn demoSwitch(p29, PullUp);
// application board joystick: up = check-in / answer, down held 1 s = clear alarms, right = lcd page
// left and centre share p13 and p14 with the arduino uart, so never press those two
const bool JOY_ACTIVE_HIGH = true;
DigitalIn joyUp(p15);
DigitalIn joyDown(p12);
DigitalIn joyRight(p16);
DigitalInOut dhtPin(p21);
// arduino console uart: p13 is the lpc tx (to arduino D2), p14 is the lpc rx (from arduino D3)
BufferedSerial arduino(p13, p14, 9600);
#if USE_WIFI
BufferedSerial esp(p9, p10, 9600);
#endif
#if USE_ETHERNET
EthernetInterface eth;
#endif

Timer sysTimer;
Ticker voiceTicker;
const uint8_t * volatile voicePtr = 0;
volatile int voiceLeft = 0;
volatile bool voiceBusy = false;
// sound settings: lower the numbers to make it quieter, SOUND_ON false mutes everything
const bool SOUND_ON = true;
const float BEEP_VOLUME = 0.04f;
const float VOICE_GAIN = 0.002f;

const int LM75_ADDR = 0x48 << 1;
const int ACC_ADDR = 0x4C << 1;

// shared state, always lock stMutex before touching it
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

// netOk means the ethernet publish worked, via is the uplink in use: 0 none, 1 ethernet, 2 wifi
State st = {250, 60, 0, 0, 0, false, -1, 0.0f, 0.0f, 300, false, false, false, false, 0, false, 0, 0, false, START_PAGE, false, 250, false, 0};
Mutex stMutex;

// lm75b temperature in tenths of a degree
int readTempTenths()
{
    char reg = 0x00;
    char data[2] = {0, 0};
    int raw = 0;

    i2c.write(LM75_ADDR, &reg, 1, true);
    i2c.read(LM75_ADDR, data, 2);

    raw = (((unsigned char)data[0] << 8) | (unsigned char)data[1]) >> 5;
    if (raw & 0x400)
    {
        raw = raw - 2048;
    }
    return (raw * 125) / 100;
}

// one accelerometer axis (0 x, 1 y, 2 z) in raw counts
int readAxis(int axis)
{
    char reg = (char)axis;
    char data = 0;
    int value = 0;

    i2c.write(ACC_ADDR, &reg, 1, true);
    i2c.read(ACC_ADDR, &data, 1);

    value = data & 0x3F;
    if (value > 31)
    {
        value = value - 64;
    }
    return value;
}

// wait for the dht pin to reach a level, returns microseconds waited or -1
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

// true while a joystick direction is pressed
bool joyHit(DigitalIn &pin)
{
    return (pin.read() == 1) == JOY_ACTIVE_HIGH;
}

bool readDht11(int &tempX10, int &rh)
{
    unsigned char data[5] = {0, 0, 0, 0, 0};
    int i = 0;
    int width = 0;
    int sum = 0;

    // start signal: low for 20 ms, then release the line
    dhtPin.output();
    dhtPin.write(0);
    ThisThread::sleep_for(20ms);
    dhtPin.write(1);
    wait_us(30);
    dhtPin.input();
    dhtPin.mode(PullUp);

    {
        // timing is tight, so block interrupts while reading the 40 bits
        CriticalSectionLock lock;

        if (waitLevel(0, 100) < 0)
        {
            return false;
        }
        if (waitLevel(1, 120) < 0)
        {
            return false;
        }
        if (waitLevel(0, 120) < 0)
        {
            return false;
        }

        for (i = 0; i < 40; i++)
        {
            if (waitLevel(1, 100) < 0)
            {
                return false;
            }
            width = waitLevel(0, 120);
            if (width < 0)
            {
                return false;
            }
            data[i / 8] = data[i / 8] << 1;
            if (width > 45)
            {
                data[i / 8] = data[i / 8] | 1;
            }
        }
    }

    dhtPin.output();
    dhtPin.write(1);

    sum = (data[0] + data[1] + data[2] + data[3]) & 0xFF;
    if (sum != data[4])
    {
        return false;
    }

    rh = data[0];
    tempX10 = data[2] * 10 + (data[3] % 10);
    return true;
}

// stull wet bulb estimate from air temperature (c) and humidity (percent)
float wetBulb(float t, float rh)
{
    float tw = t * atanf(0.151977f * sqrtf(rh + 8.313659f));
    tw = tw + atanf(t + rh) - atanf(rh - 1.676331f);
    tw = tw + 0.00391838f * powf(rh, 1.5f) * atanf(0.023101f * rh);
    tw = tw - 4.686035f;
    return tw;
}

// activity class from three window features: 0 rest, 1 light work, 2 heavy work
// a small hand-set decision tree (two splits); the D lines sent in data collection mode can be used to re-tune it
int classifyActivity(int meanX10, int maxDelta, int stillPct)
{
    if (stillPct >= 80 && meanX10 < 35)
    {
        return 0;
    }
    if (meanX10 < 100 && maxDelta < 25)
    {
        return 1;
    }
    return 2;
}

// plays one 8 khz sample per tick through the speaker pin
void voiceTick()
{
    float duty = 0.0f;

    if (voiceLeft > 0)
    {
        duty = 0.5f + ((int)(*voicePtr) - 128) * VOICE_GAIN;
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

// start one phrase from voice_data.h, ignored if one is already playing
void startVoice(int id)
{
    if (!SOUND_ON || voiceBusy || id < 0 || id >= VOICE_COUNT)
    {
        return;
    }
    voicePtr = voice_table[id];
    voiceLeft = voice_length[id];
    speaker.period_us(16);
    voiceBusy = true;
    voiceTicker.attach(&voiceTick, 125us);
}

void sensorThread()
{
    int ax = 0;
    int ay = 0;
    int az = 0;
    int px = 0;
    int py = 0;
    int pz = 0;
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
    int tempX10 = 250;
    int rh = 60;
    bool demo = false;
    bool fault = false;
    char wake[2] = {0x07, 0x01};
    bool joyOk = false;
    bool rightNow = false;
    bool rightPrev = false;
    int downMs = 0;

    // joystick pins idle low (pull down) when the switches close to 3.3 V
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
    // if a direction reads pressed at start the polarity is wrong, so the joystick stays off
    joyOk = !(joyHit(joyUp) || joyHit(joyDown) || joyHit(joyRight));
    stMutex.lock();
    st.joyOk = joyOk;
    stMutex.unlock();

    // wake the accelerometer
    i2c.write(ACC_ADDR, wake, 2);
    px = readAxis(0);
    py = readAxis(1);
    pz = readAxis(2);

    while (true)
    {
        ax = readAxis(0);
        ay = readAxis(1);
        az = readAxis(2);
        delta = abs(ax - px) + abs(ay - py) + abs(az - pz);
        px = ax;
        py = ay;
        pz = az;

        // activity window: 40 samples is 2 seconds
        winSum = winSum + delta;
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
            act = classifyActivity(meanX10, winMax, stillPct);


            stMutex.lock();
            st.act = act;
            stMutex.unlock();

            winCount = 0;
            winSum = 0;
            winMax = 0;
            winStill = 0;
        }

        // acknowledge from the supervisor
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

        // fall: a hard impact followed by two seconds of stillness
        if (delta > 30)
        {
            fallPending = true;
            stillMs = 0;
            sinceImpactMs = 0;
        }
        if (fallPending)
        {
            sinceImpactMs = sinceImpactMs + 50;
            if (delta < 4)
            {
                stillMs = stillMs + 50;
            }
            else
            {
                stillMs = 0;
            }
            if (stillMs >= 2000)
            {
                // ask the worker first, the alarm only starts if nobody answers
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

        // the worker has 10 seconds to answer the fall question
        if (fallAsk)
        {
            askMs = askMs + 50;
            if (askMs >= FALL_CONFIRM_MS)
            {
                fallAsk = false;
                stMutex.lock();
                st.fallAsk = false;
                st.latched = st.latched | 2;
                stMutex.unlock();
            }
        }

        // check-in button: short press resets inactivity, 2 s hold is an sos
        pressed = (checkIn.read() == 0) || (joyOk && joyHit(joyUp));
        if (pressed)
        {
            pressMs = pressMs + 50;
            if (pressMs == 2000)
            {
                stMutex.lock();
                st.latched = st.latched | 1;
                stMutex.unlock();
            }
        }
        else
        {
            if (pressMs > 0 && pressMs < 2000)
            {
                inactMs = 0;
                fallAsk = false;
                stMutex.lock();
                st.inactiveWarn = false;
                st.fallAsk = false;
                st.ackFlag = true;
                stMutex.unlock();
            }
            pressMs = 0;
        }

        stMutex.lock();
        st.joyRaw = (joyUp.read() ? 1 : 0) | (joyDown.read() ? 2 : 0) | (joyRight.read() ? 4 : 0);
        stMutex.unlock();

        // joystick down held for 1 s clears the alarms on the unit
        if (joyOk && joyHit(joyDown))
        {
            downMs = downMs + 50;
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

        // joystick right switches the lcd page
        rightNow = joyOk && joyHit(joyRight);
        if (rightNow && !rightPrev)
        {
            stMutex.lock();
            st.page = (st.page + 1) % 4;
            stMutex.unlock();
        }
        rightPrev = rightNow;

        // inactivity: warn first, then raise the inactive flag
        if (delta < 4)
        {
            inactMs = inactMs + 50;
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
            st.latched = st.latched | 4;
            stMutex.unlock();
        }

        // once per second: read the temperature sensors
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
                // dht11 not answering, fall back to the board sensor
                fault = true;
                tempX10 = lmT;
                rh = 60;
            }
            if (dhtOk && abs(dhtT - lmT) > 60)
            {
                fault = true;
            }

            if (demo)
            {
                tempX10 = 250 + (int)(pot2.read() * 200.0f);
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

// once per second: wbgt, risk level and minutes to danger
void logicThread()
{
    float ring[WINDOW];
    int idx = 0;
    int count = 0;
    int i = 0;
    int start = 0;
    int pos = 0;
    int tempX10 = 0;
    int rh = 0;
    int warn = 0;
    int caution = 0;
    int danger = 0;
    int warnLimit = 0;
    int shift = 0;
    int cls = 0;
    int effX10 = 0;
    int risk = 0;
    int mins = -1;
    int m = 0;
    float sun = 0.0f;
    float workload = 0.0f;
    float tc = 0.0f;
    float rhf = 0.0f;
    float tw = 0.0f;
    float wbgt = 0.0f;
    float eff = 0.0f;
    float t = 0.0f;
    float y = 0.0f;
    float sumT = 0.0f;
    float sumY = 0.0f;
    float sumTY = 0.0f;
    float sumTT = 0.0f;
    float den = 0.0f;
    float slope = 0.0f;
    float secs = 0.0f;

    while (true)
    {
        stMutex.lock();
        tempX10 = st.tempX10;
        rh = st.rh;
        sun = st.sun;
        workload = st.workload;
        warn = st.warnX10;
        stMutex.unlock();

        tc = tempX10 / 10.0f;
        rhf = (float)rh;
        if (rhf < 5.0f)
        {
            rhf = 5.0f;
        }
        if (rhf > 99.0f)
        {
            rhf = 99.0f;
        }

        // outdoor wbgt, the sun pot adds to the globe temperature
        tw = wetBulb(tc, rhf);
        wbgt = 0.7f * tw + 0.2f * (tc + 10.0f * sun) + 0.1f * tc;

        eff = wbgt;
        effX10 = (int)(eff * 10.0f);

        // heavier work lowers the safe limit: pick the limits for the workload class
        cls = 0;
        if (workload > 0.75f)
        {
            cls = 2;
        }
        else if (workload > 0.25f)
        {
            cls = 1;
        }

        // the supervisor setting 30.0 means standard limits, each step moves all limits by 1.0 c
        shift = warn - 300;
        caution = CAUTION_X10[cls] + shift;
        warnLimit = WARN_X10[cls] + shift;
        danger = warnLimit + DANGER_MARGIN_X10;
        risk = 0;
        if (effX10 >= caution)
        {
            risk = 1;
        }
        if (effX10 >= warnLimit)
        {
            risk = 2;
        }
        if (effX10 >= danger)
        {
            risk = 3;
        }

        // straight line through the last 60 seconds
        ring[idx] = eff;
        idx = (idx + 1) % WINDOW;
        if (count < WINDOW)
        {
            count++;
        }

        mins = -1;
        if (count >= 10)
        {
            sumT = 0.0f;
            sumY = 0.0f;
            sumTY = 0.0f;
            sumTT = 0.0f;
            start = (idx - count + WINDOW) % WINDOW;
            for (i = 0; i < count; i++)
            {
                pos = (start + i) % WINDOW;
                y = ring[pos];
                t = (float)i;
                sumT = sumT + t;
                sumY = sumY + y;
                sumTY = sumTY + t * y;
                sumTT = sumTT + t * t;
            }
            den = count * sumTT - sumT * sumT;
            slope = 0.0f;
            if (den > 0.0f)
            {
                slope = (count * sumTY - sumT * sumY) / den;
            }

            if (effX10 >= danger)
            {
                mins = 0;
            }
            else if (slope > 0.005f)
            {
                secs = (danger / 10.0f - eff) / slope;
                m = (int)(secs / 60.0f) + 1;
                if (m > 99)
                {
                    m = 99;
                }
                mins = m;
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

// led, buzzer and lcd, runs even if the comms or network thread is stuck
void lcdLine(int y, const char *text)
{
    lcd.locate(0, y);
    lcd.printf("%-21.21s", text);
}

void alarmThread()
{
    const char *names[4] = {"SAFE", "CAUTION", "WARNING", "DANGER"};
    const char *actNames[3] = {"REST", "LIGHT", "HEAVY"};
    const char *pageNames[4] = {"HOME", "WORKER", "SENSORS", "SYSTEM"};
    const char *via[3] = {"--", "ETH", "WIFI"};
    const char *mode = "LIVE";
    char row[32];
    int uplink = 0;
    int page = 0;
    bool dhtOk = false;
    int lmX10 = 0;
    bool netOk = false;
    bool wifiOk = false;
    bool joyOk = false;
    int joyRaw = 0;
    int seq = 0;
    int warnX10 = 300;
    int tick = 0;
    int tempX10 = 0;
    int rh = 0;
    int wbgtX10 = 0;
    int risk = 0;
    int latched = 0;
    int flags = 0;
    int mins = 0;
    bool fault = false;
    bool demo = false;
    bool inactiveWarn = false;
    bool urgent = false;
    int act = 0;
    bool fallAsk = false;
    bool prevFallAsk = false;
    bool prevInactive = false;
    int prevRisk = 0;
    uint32_t lastVoiceMs = 0;
    uint32_t nowMs = 0;

    while (true)
    {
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
        dhtOk = st.dhtOk;
        lmX10 = st.lmX10;
        netOk = st.netOk;
        wifiOk = st.wifiOk;
        joyOk = st.joyOk;
        joyRaw = st.joyRaw;
        seq = st.seq;
        warnX10 = st.warnX10;
        stMutex.unlock();

        flags = latched;
        if (fault)
        {
            flags = flags | 8;
        }
        urgent = ((latched & 7) != 0) || (risk == 3);

        if (fallAsk)
        {
            // asking the worker: blue blink, the voice does the talking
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
            // led blinks all the time, the sound is one short beep every second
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

        // voice prompts: once when something changes, again every few seconds while it lasts
        nowMs = (uint32_t)std::chrono::duration_cast<std::chrono::milliseconds>(sysTimer.elapsed_time()).count();
        if (!voiceBusy)
        {
            if (fallAsk && (!prevFallAsk || (nowMs - lastVoiceMs) > 6000))
            {
                startVoice(VOICE_FALL);
                lastVoiceMs = nowMs;
            }
            else if (risk == 3 && (prevRisk != 3 || (nowMs - lastVoiceMs) > 12000))
            {
                startVoice(VOICE_DANGER);
                lastVoiceMs = nowMs;
            }
            else if (risk == 2 && prevRisk < 2)
            {
                startVoice(VOICE_WARNING);
                lastVoiceMs = nowMs;
            }
            else if (inactiveWarn && (!prevInactive || (nowMs - lastVoiceMs) > 8000))
            {
                startVoice(VOICE_CHECKIN);
                lastVoiceMs = nowMs;
            }
            prevFallAsk = fallAsk;
            prevInactive = inactiveWarn;
            prevRisk = risk;
        }

        // lcd refresh twice a second, four pages, the joystick (right) changes the page
        if (tick % 10 == 0)
        {
            mode = "LIVE";
            if (demo)
            {
                mode = "DEMO";
            }
            if (risk < 0 || risk > 3)
            {
                risk = 0;
            }
            if (act < 0 || act > 2)
            {
                act = 0;
            }
            if (uplink < 0 || uplink > 2)
            {
                uplink = 0;
            }

            snprintf(row, sizeof(row), "%s %d/4 %s %s", pageNames[page], page + 1, mode, via[uplink]);
            lcdLine(0, row);

            if (page == 0)
            {
                snprintf(row, sizeof(row), "WBGT %d.%dC %s", wbgtX10 / 10, wbgtX10 % 10, names[risk]);
                lcdLine(8, row);
                snprintf(row, sizeof(row), "T%d.%dC RH %d%%", tempX10 / 10, tempX10 % 10, rh);
                lcdLine(16, row);
                if (mins < 0)
                {
                    snprintf(row, sizeof(row), "Danger in: --");
                }
                else
                {
                    snprintf(row, sizeof(row), "Danger in: %d min", mins);
                }
                lcdLine(24, row);
            }
            else if (page == 1)
            {
                snprintf(row, sizeof(row), "Activity: %s", actNames[act]);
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
                snprintf(row, sizeof(row), "Flags:%d Inact:%s", flags, inactiveWarn ? "YES" : "NO");
                lcdLine(24, row);
            }
            else if (page == 2)
            {
                snprintf(row, sizeof(row), "DHT11: %s", fault ? "FAULT (LM75)" : "OK");
                lcdLine(8, row);
                snprintf(row, sizeof(row), "LM75 %d.%dC", lmX10 / 10, lmX10 % 10);
                lcdLine(16, row);
                snprintf(row, sizeof(row), "Warn limit %d.%d", warnX10 / 10, warnX10 % 10);
                lcdLine(24, row);
            }
            else
            {
                snprintf(row, sizeof(row), "ETH:%s WIFI:%s", netOk ? "ok" : "--", wifiOk ? "ok" : "--");
                lcdLine(8, row);
                snprintf(row, sizeof(row), "Joy %s U%d D%d R%d", joyOk ? "ok" : "OFF", joyRaw & 1, (joyRaw >> 1) & 1, (joyRaw >> 2) & 1);
                lcdLine(16, row);
                snprintf(row, sizeof(row), "Seq %d", seq);
                lcdLine(24, row);
            }

            // the last line shows an active question or alarm on every page
            if (fallAsk)
            {
                lcdLine(24, "FALL? push joy UP");
            }
            else if ((latched & 7) != 0)
            {
                snprintf(row, sizeof(row), "ALARM %d hold DOWN", latched & 7);
                lcdLine(24, row);
            }
        }

        tick++;
        ThisThread::sleep_for(50ms);
    }
}

// Send telemetry directly to the ESP-01S over UART.
// commands from the arduino: C,<limit x10> sets the warning limit, K clears the alarms
void handleCommand(char *line)
{
    int val = 0;

    if (line[0] == 'C' && line[1] == ',')
    {
        val = atoi(&line[2]);
        if (val >= 200 && val <= 400)
        {
            stMutex.lock();
            st.warnX10 = val;
            stMutex.unlock();
        }
    }
    else if (line[0] == 'K')
    {
        stMutex.lock();
        st.ackFlag = true;
        stMutex.unlock();
    }
}

void commsThread()
{
    char buf[32];
    char ebuf[32];
    char out[96];
    char c = 0;
    int idx = 0;
    int eidx = 0;
    int len = 0;
    int seq = 0;
    int loops = 0;
    int tempX10 = 0;
    int rh = 0;
    int wbgtX10 = 0;
    int risk = 0;
    int flags = 0;
    int mins = 0;
    int act = 0;
    int demo = 0;
    int ask = 0;
    int uplink = 0;
    int espWifi = 0;
    int espAgeMs = 100000;
    bool ethOk = false;
    bool wifiOk = false;

    while (true)
    {
        while (arduino.readable())
        {
            arduino.read(&c, 1);
            if (c == '\n')
            {
                buf[idx] = '\0';
                idx = 0;
                handleCommand(buf);
            }
            else if (c != '\r')
            {
                if (idx < 30)
                {
                    buf[idx] = c;
                    idx++;
                }
            }
        }

#if USE_WIFI
        // the esp sends "W,1" once a second while wifi and the broker are up, "W,0" otherwise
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
                    ebuf[eidx] = c;
                    eidx++;
                }
            }
        }
        if (espAgeMs < 100000)
        {
            espAgeMs = espAgeMs + 20;
        }
#endif

        // once per second: the status line, which is also the heartbeat
        if (loops % 50 == 0)
        {
            stMutex.lock();
            tempX10 = st.tempX10;
            rh = st.rh;
            wbgtX10 = st.wbgtX10;
            risk = st.risk;
            flags = st.latched;
            if (st.fault)
            {
                flags = flags | 8;
            }
            mins = st.mins;
            act = st.act;
            demo = st.demo ? 1 : 0;
            ask = st.fallAsk ? 1 : 0;
            ethOk = st.netOk;
            stMutex.unlock();

            // uplink in use: ethernet first, wifi while ethernet is down
            wifiOk = (espWifi == 1) && (espAgeMs < 3000);
            uplink = 0;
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

            len = snprintf(out, sizeof(out), "S,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d\n", seq, tempX10, rh, wbgtX10, risk, flags, mins, act, demo, ask);
            arduino.write(out, len);
#if USE_WIFI
            // wifi is the backup: the esp only gets the line while ethernet is not publishing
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

#if USE_ETHERNET
// mqtt remaining length encoding, returns bytes used
int putLength(unsigned char *dst, int len)
{
    int n = 0;
    int digit = 0;

    do
    {
        digit = len % 128;
        len = len / 128;
        if (len > 0)
        {
            digit = digit | 0x80;
        }
        dst[n] = (unsigned char)digit;
        n++;
    } while (len > 0);
    return n;
}

// two byte length then the text, returns bytes used
int putString(unsigned char *dst, const char *text)
{
    int n = (int)strlen(text);

    dst[0] = (unsigned char)(n >> 8);
    dst[1] = (unsigned char)(n & 0xFF);
    memcpy(&dst[2], text, n);
    return n + 2;
}

// one mqtt publish: connect, publish at qos 0, disconnect
bool mqttPublish(SocketAddress &addr, const char *topic, const char *payload)
{
    TCPSocket sock;
    unsigned char pkt[320];
    unsigned char ack[4] = {0, 0, 0, 0};
    const unsigned char head[10] = {0x00, 0x04, 'M', 'Q', 'T', 'T', 0x04, 0x02, 0x00, 0x3C};
    const unsigned char bye[2] = {0xE0, 0x00};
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
        // connect packet: protocol name, level 4, clean session, keepalive 60 s, client id
        bodyLen = 10 + 2 + (int)strlen(CLIENT_ID);
        pos = 0;
        pkt[pos] = 0x10;
        pos++;
        pos = pos + putLength(&pkt[pos], bodyLen);
        memcpy(&pkt[pos], head, 10);
        pos = pos + 10;
        pos = pos + putString(&pkt[pos], CLIENT_ID);

        if (sock.send(pkt, pos) > 0)
        {
            got = sock.recv(ack, 4);
            if (got >= 4 && ack[0] == 0x20 && ack[3] == 0x00)
            {
                // publish packet
                bodyLen = 2 + topicLen + payloadLen;
                pos = 0;
                pkt[pos] = 0x30;
                pos++;
                pos = pos + putLength(&pkt[pos], bodyLen);
                pos = pos + putString(&pkt[pos], topic);
                memcpy(&pkt[pos], payload, payloadLen);
                pos = pos + payloadLen;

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

// runs on its own, so a missing cable never slows the alarms
void netThread()
{
    SocketAddress addr;
    char json[240];
    bool connected = false;
    bool resolved = false;
    int fails = 0;
    int len = 0;
    int seq = 0;
    int tempX10 = 0;
    int rh = 0;
    int wbgtX10 = 0;
    int risk = 0;
    int flags = 0;
    int mins = 0;
    int act = 0;
    int demo = 0;
    int ask = 0;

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

        stMutex.lock();
        tempX10 = st.tempX10;
        rh = st.rh;
        wbgtX10 = st.wbgtX10;
        risk = st.risk;
        flags = st.latched;
        if (st.fault)
        {
            flags = flags | 8;
        }
        mins = st.mins;
        act = st.act;
        demo = st.demo ? 1 : 0;
        ask = st.fallAsk ? 1 : 0;
        seq = st.seq;
        stMutex.unlock();

        // same fields as the esp bridge sends, via 1 means ethernet
        len = snprintf(json, sizeof(json),
                       "{\"seq\":%d,\"temp\":%d.%d,\"rh\":%d,\"wbgt\":%d.%d,\"risk\":%d,\"flags\":%d,\"mins\":%d,\"act\":%d,\"demo\":%d,\"ask\":%d,"
                       "\"sos\":%d,\"fall\":%d,\"inact\":%d,\"fault\":%d,\"via\":1}",
                       seq, tempX10 / 10, tempX10 % 10, rh, wbgtX10 / 10, wbgtX10 % 10, risk, flags, mins, act, demo, ask,
                       flags & 1, (flags >> 1) & 1, (flags >> 2) & 1, (flags >> 3) & 1);

        if (len > 0 && mqttPublish(addr, MQTT_TOPIC, json))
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
                // start again: new address and new dns lookup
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

Thread sensorT(osPriorityNormal, 3072);
Thread logicT(osPriorityNormal, 3072);
Thread alarmT(osPriorityAboveNormal, 4096);
Thread commsT(osPriorityNormal, 3072);
#if USE_ETHERNET
Thread netT(osPriorityBelowNormal, 4096);
#endif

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
