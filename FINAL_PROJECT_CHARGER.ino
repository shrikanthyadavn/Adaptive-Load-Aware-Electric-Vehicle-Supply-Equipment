#include <Wire.h>
#include <Adafruit_INA219.h>
#include <math.h>
#include <stdio.h>

// Original pins, sensor configuration, battery limits and PWM settings.
#define SDA_PIN 21
#define SCL_PIN 22
const int MOSFET_PIN = 4;
HardwareSerial RS485Serial(2);
float buildingVDC = 0.0;
float buildingIDC = 0.0;
float buildingPDC = 0.0;

const uint8_t INA219_ADDR = 0x40;
Adafruit_INA219 ina219(INA219_ADDR);
const uint16_t INA219_CONFIG_AVG128 = 0x3FFF;
const float VOLT_MIN = 6.0;
const float VOLT_MAX = 8.4;
const float HYSTERESIS = 0.05;
const float V_GAIN = 1.000;
const float V_OFFSET = 0.000;
const float I_GAIN = 1.000;
float iZeroOffset_mA = 0.0;
const float ZERO_OFFSET_LIMIT_MA = 30.0;
const int PWM_FREQ = 1000;
const int PWM_RES = 10;
const int PWM_MAX = (1 << PWM_RES) - 1;
const int rampSteps[] = {10, 20, 40, 60, 80, 100};
const int rampCount = sizeof(rampSteps) / sizeof(rampSteps[0]);
const unsigned long STEP_SETTLE_MS = 500;
const unsigned long LOOP_MS = 800;
bool mosfetOn = false;
int currentPwmPercent = 0;
float rawBusV = 0.0;

// ADDED: decentralized control of TOTAL building DC load, chargers included.
const float BUILDING_LIMIT_W = 75.0f;
const float BUILDING_RECOVER_W = 70.0f;
const unsigned long BUILDING_TIMEOUT_MS = 3000;
const unsigned long RECOVERY_MS = 4000; // Charger 1; use a different delay for charger 2.
const int PWM_REDUCE_STEP = 10;
const int PWM_RECOVER_STEP = 5;
const int PWM_START_PERCENT = 10;

// PROVISIONAL commissioning cutoff, NOT a verified HONGLI cell rating.
// Use an appropriate 2S CC/CV charger and balancing/protection BMS.
// Set hardware charging current BELOW this cutoff (e.g. 0.40 A for testing),
// only after confirming that current is permitted by the cells and hardware.
// Averaged INA219 readings + software cannot limit instantaneous PWM current.
const float CURRENT_CUTOFF_MA = 7000.0f;
const unsigned long SAFETY_POLL_MS = 160;

bool buildingSeen = false;
bool buildingInvalid = false;
bool buildingFramePending = false;
bool overloadSeen = false;
bool lowLoadTiming = false;
// Fault flags are NON-LATCHING: they are recalculated on every check and clear
// by themselves as soon as readings return to normal.
bool overcurrentLatched = false;
bool sensorFaultLatched = false;
bool pwmReady = false;
unsigned long lastBuildingMs = 0;
unsigned long lowLoadSinceMs = 0;
unsigned long lastSafetyMs = 0;
int buildingPwmLimit = 0;
const char *algorithmAction = "WAIT BUILDING DATA";
char rxLine[96];
size_t rxLength = 0;
bool rxDiscard = false;
unsigned long lastRxByteMs = 0;

bool buildingFresh()
{
  return buildingSeen && !buildingInvalid &&
         (unsigned long)(millis() - lastBuildingMs) < BUILDING_TIMEOUT_MS;
}

// Nonblocking replacement: same V,I,P protocol; invalid data cannot enable charging.
void receiveBuildingData()
{
  if ((rxLength || rxDiscard) &&
      (unsigned long)(millis() - lastRxByteMs) > 250)
  {
    rxLength = 0;
    rxDiscard = false;
    buildingInvalid = true;
  }
  while (RS485Serial.available())
  {
    char ch = (char)RS485Serial.read();
    lastRxByteMs = millis();
    if (ch == '\r') continue;
    if (ch == '\n')
    {
      rxLine[rxLength] = '\0';
      float v, i, p;
      char extra;
      bool valid = !rxDiscard &&
        sscanf(rxLine, "%f,%f,%f %c", &v, &i, &p, &extra) == 3;
      if (valid)
      {
        valid = isfinite(v) && isfinite(i) && isfinite(p) &&
                v > 0.0f && v <= 26.0f && i >= 0.0f && p >= 0.0f &&
                fabsf(p - v * i) <= 0.10f + 0.02f * p;
      }
      if (valid)
      {
        buildingVDC = v;
        buildingIDC = i;
        buildingPDC = p;
        buildingSeen = true;
        buildingInvalid = false;
        lastBuildingMs = millis();
        buildingFramePending = true;
        if (p >= BUILDING_LIMIT_W) overloadSeen = true;
      }
      else buildingInvalid = true;
      rxLength = 0;
      rxDiscard = false;
    }
    else if (!rxDiscard)
    {
      if (rxLength < sizeof(rxLine) - 1) rxLine[rxLength++] = ch;
      else { rxDiscard = true; buildingInvalid = true; }
    }
  }
}

void updateBuildingAlgorithm()
{
  unsigned long now = millis();
  if (!buildingFresh())
  {
    buildingPwmLimit = 0;
    lowLoadTiming = false;
    buildingFramePending = false;
    algorithmAction = buildingInvalid ? "INVALID BUILDING DATA" :
                      (buildingSeen ? "BUILDING DATA TIMEOUT" : "WAIT BUILDING DATA");
    return;
  }
  if (overloadSeen || buildingPDC >= BUILDING_LIMIT_W)
  {
    buildingPwmLimit = 0;
    lowLoadTiming = false;
    overloadSeen = false;
    buildingFramePending = false;
    algorithmAction = "BUILDING >=75W -> CUT";
    return;
  }
  // React only once per newly received broadcast, never once per fast poll.
  if (!buildingFramePending) return;
  buildingFramePending = false;
  if (buildingPDC >= BUILDING_RECOVER_W)
  {
    lowLoadTiming = false;
    buildingPwmLimit -= PWM_REDUCE_STEP;
    if (buildingPwmLimit < 0) buildingPwmLimit = 0;
    algorithmAction = buildingPwmLimit ? "REDUCE PWM" : "WAIT LOAD <70W";
    return;
  }
  if (!lowLoadTiming)
  {
    lowLoadTiming = true;
    lowLoadSinceMs = now;
  }
  if ((unsigned long)(now - lowLoadSinceMs) >= RECOVERY_MS)
  {
    if (buildingPwmLimit == 0) buildingPwmLimit = PWM_START_PERCENT;
    else buildingPwmLimit += PWM_RECOVER_STEP;
    if (buildingPwmLimit > 100) buildingPwmLimit = 100;
    lowLoadSinceMs = now;
    algorithmAction = buildingPwmLimit == 100 ? "FULL PWM" : "INCREASE PWM";
  }
  else algorithmAction = buildingPwmLimit ? "HOLD / RECOVERY DELAY" : "WAIT 4s BELOW 70W";
}

// Original output mapping, with an added upper limit and fault interlock.
void setPwmPercent(int pct)
{
  if (!pwmReady || !buildingFresh() || overcurrentLatched || sensorFaultLatched)
    pct = 0;
  if (pct > buildingPwmLimit) pct = buildingPwmLimit;
  if (pct <= 0)
  {
    if (pwmReady) ledcWrite(MOSFET_PIN, 0);
    currentPwmPercent = 0;
  }
  else if (pct >= 100)
  {
    ledcWrite(MOSFET_PIN, PWM_MAX);
    currentPwmPercent = 100;
  }
  else
  {
    ledcWrite(MOSFET_PIN, map(pct, 0, 100, 0, PWM_MAX));
    currentPwmPercent = pct;
  }
}

void mosfetCut()
{
  setPwmPercent(0);
  mosfetOn = false;
}

bool inaPresent()
{
  Wire.beginTransmission(INA219_ADDR);
  return Wire.endTransmission() == 0;
}

void inaWriteConfig(uint16_t value)
{
  Wire.beginTransmission(INA219_ADDR);
  Wire.write(0x00);
  Wire.write((value >> 8) & 0xFF);
  Wire.write(value & 0xFF);
  Wire.endTransmission();
}

float readVoltage()
{
  rawBusV = ina219.getBusVoltage_V();
  return rawBusV * V_GAIN + V_OFFSET;
}

float readCurrent_mA()
{
  return (ina219.getCurrent_mA() - iZeroOffset_mA) * I_GAIN;
}

// ADDED: reject local sensor math overflow or register read failure.
bool inaMathOK()
{
  Wire.beginTransmission(INA219_ADDR);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom(INA219_ADDR, (uint8_t)2) != 2) return false;
  uint16_t value = ((uint16_t)Wire.read() << 8);
  value |= (uint8_t)Wire.read();
  return (value & 0x0001) == 0;
}

bool checkProtection(float v, float c)
{
  // Non-latching: each flag reflects the live reading and clears when it is normal.
  bool sensorBad = !isfinite(v) || !isfinite(c) || !inaMathOK();
  if (sensorBad && !sensorFaultLatched)
    Serial.println("Invalid INA219 reading -> CUT (auto-resumes when readings are normal)");
  sensorFaultLatched = sensorBad;
  if (sensorBad)
  {
    mosfetCut();
    return false;
  }

  bool overBad = fabsf(c) >= CURRENT_CUTOFF_MA;
  if (overBad && !overcurrentLatched)
    Serial.printf("Overcurrent %.1fmA >= %.1fmA -> CUT (auto-resumes when current is normal)\n",
                  fabsf(c), CURRENT_CUTOFF_MA);
  overcurrentLatched = overBad;
  if (overBad)
  {
    mosfetCut();
    return false;
  }

  if (v <= VOLT_MIN || v >= VOLT_MAX)
  {
    if (mosfetOn || currentPwmPercent > 0)
      Serial.println("Voltage outside 3-4.2 V -> MOSFET CUT"); // original text retained
    mosfetCut();
    return false;
  }
  return true;
}

void measureCurrentZero()
{
  const int N = 10;
  float sum = 0.0;
  for (int i = 0; i < N; i++)
  {
    sum += ina219.getCurrent_mA();
    delay(150);
  }
  float off = sum / N;
  if (fabs(off) <= ZERO_OFFSET_LIMIT_MA)
  {
    iZeroOffset_mA = off;
    Serial.printf("Current zero offset = %.2f mA\n", iZeroOffset_mA);
  }
  else
  {
    iZeroOffset_mA = 0.0;
    Serial.printf("Zero offset %.1f mA looks like real current - not applied\n", off);
  }
}

void printStatus(float v, float i_mA)
{
  Serial.printf(
    "BAT=%.3fV I=%.1fmA STATE=%s PWM=%d%% | BUILDING VDC=%.3fV IDC=%.3fA PDC=%.3fW\n",
    v, i_mA, mosfetOn ? "ON" : "CUT", currentPwmPercent,
    buildingVDC, buildingIDC, buildingPDC);

  const char *action = overcurrentLatched ? "OVERCURRENT: WAITING FOR NORMAL CURRENT" :
    (sensorFaultLatched ? "SENSOR FAULT: WAITING FOR VALID READINGS" :
     (!pwmReady ? "PWM INIT FAILED" :
      ((v <= VOLT_MIN || v >= VOLT_MAX) ? "BATTERY VOLTAGE CUT" : algorithmAction)));
  if (!buildingFresh())
  {
    Serial.printf("ALGO | Building data INVALID/STALE: headroom N/A | PWM=%d%% | Action=%s\n",
                  currentPwmPercent, action);
    return;
  }
  float availableW = BUILDING_LIMIT_W - buildingPDC;
  if (availableW < 0) availableW = 0;
  Serial.printf(
    "ALGO | Building=%.3f/75.000W (%.1f%% used) | Shared available=%.3fW (%.1f%%) | PWM=%d%% duty | Limit=%d%% | Charger VxI estimate=%.3fW | Action=%s\n",
    buildingPDC, 100.0f * buildingPDC / BUILDING_LIMIT_W,
    availableW, 100.0f * availableW / BUILDING_LIMIT_W,
    currentPwmPercent, buildingPwmLimit, v * i_mA / 1000.0f, action);
}

// Same total wait periods; keep receiving and checking protection during waits.
bool monitoredWait(unsigned long duration)
{
  unsigned long start = millis();
  bool safe = true;
  while ((unsigned long)(millis() - start) < duration)
  {
    receiveBuildingData();
    updateBuildingAlgorithm();
    if (!buildingFresh() || buildingPwmLimit == 0)
    {
      mosfetCut();
      safe = false;
    }
    else if (currentPwmPercent > buildingPwmLimit)
      setPwmPercent(buildingPwmLimit);

    if ((unsigned long)(millis() - lastSafetyMs) >= SAFETY_POLL_MS)
    {
      lastSafetyMs = millis();
      if (!inaPresent())
      {
        if (!sensorFaultLatched)
          Serial.println("INA219 not responding -> CUT (auto-resumes when sensor responds)");
        sensorFaultLatched = true;
        mosfetCut();
        safe = false;
      }
      else if (!checkProtection(readVoltage(), readCurrent_mA())) safe = false;
    }
    delay(10);
  }
  return safe;
}

bool softStartRamp()
{
  for (int i = 0; i < rampCount; i++)
  {
    receiveBuildingData();
    updateBuildingAlgorithm();
    if (!buildingFresh() || buildingPwmLimit == 0 ||
        !checkProtection(readVoltage(), readCurrent_mA()))
    {
      mosfetCut();
      return false;
    }
    setPwmPercent(rampSteps[i]);
    bool safe = monitoredWait(STEP_SETTLE_MS);
    float v = readVoltage();
    float c = readCurrent_mA();
    Serial.printf("Ramp %3d%% Vraw=%.3fV V=%.3fV I=%.1fmA\n",
                  currentPwmPercent, rawBusV, v, c);
    if (v <= VOLT_MIN || v >= VOLT_MAX)
    {
      Serial.println("Voltage out of range during ramp -> CUT");
      mosfetCut();
      return false;
    }
    if (!safe || !checkProtection(v, c) || currentPwmPercent == 0)
    {
      mosfetCut();
      return false;
    }
    if (currentPwmPercent >= buildingPwmLimit) break;
  }
  mosfetOn = true;
  if (currentPwmPercent == 100) Serial.println("Soft-start complete: FULL ON");
  else Serial.printf("Soft-start complete: BUILDING-LIMITED %d%%\n", currentPwmPercent);
  return true;
}

void setup()
{
  Serial.begin(115200);
  RS485Serial.begin(9600, SERIAL_8N1, 16, 17);
  delay(100);
  pinMode(MOSFET_PIN, OUTPUT);
  digitalWrite(MOSFET_PIN, LOW);
  pwmReady = ledcAttach(MOSFET_PIN, PWM_FREQ, PWM_RES);
  mosfetCut();
  Wire.begin(SDA_PIN, SCL_PIN);
  if (!ina219.begin())
  {
    Serial.println("INA219 not found - charger stays CUT");
    sensorFaultLatched = true;
  }
  else
  {
    ina219.setCalibration_32V_2A();
    inaWriteConfig(INA219_CONFIG_AVG128);
    delay(300);
    measureCurrentZero();
  }
  // Discard broadcasts accumulated during boot calibration; require a new full line.
  while (RS485Serial.available()) RS485Serial.read();
  rxDiscard = true;
  lastRxByteMs = millis();
  Serial.println("ALGO: 75W limit; recover below 70W; 3s timeout; 7000mA cutoff, auto-resume");
}

// One control cycle (original loop body, unchanged logic).
void runCycle()
{
  receiveBuildingData();
  updateBuildingAlgorithm();
  if (!inaPresent())
  {
    mosfetCut();
    sensorFaultLatched = true;
    Serial.println("INA219 not responding -> CUT (auto-resumes when sensor responds)");
    monitoredWait(LOOP_MS);
    return;
  }
  float busV = readVoltage();
  float cur_mA = readCurrent_mA();
  if (!checkProtection(busV, cur_mA) || !pwmReady ||
      !buildingFresh() || buildingPwmLimit == 0)
  {
    mosfetCut();
    printStatus(busV, cur_mA);
    monitoredWait(LOOP_MS);
    return;
  }
  if (!mosfetOn)
  {
    if (busV > (VOLT_MIN + HYSTERESIS) && busV < (VOLT_MAX - HYSTERESIS))
    {
      Serial.println("Voltage OK -> starting soft-start ramp");
      softStartRamp();
      printStatus(readVoltage(), readCurrent_mA());
    }
    else
    {
      printStatus(busV, cur_mA);
      Serial.println("Voltage not in restore window - remaining CUT");
      monitoredWait(LOOP_MS);
    }
    return;
  }
  setPwmPercent(buildingPwmLimit);
  printStatus(busV, cur_mA);
  monitoredWait(LOOP_MS);
}

void loop()
{
  runCycle();
  Serial.println(); // blank line after each iteration for readability
}