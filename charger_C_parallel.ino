/*
  Smart BMS Charger - ESP32 + INA219 + IRLZ44N (2 cells parallel)

  - MOSFET gate on GPIO16 (LEDC PWM) with soft-start ramp 10 -> 100 %
  - Only protection: battery voltage must stay between 3.0 V and 4.2 V
  - INA219 voltage + current are printed on Serial (115200) only
  - No temperature sensor, no LCD, no current cut-off
  - Needs ESP32 Arduino core 3.x (ledcAttach / ledcWrite(pin, duty))

  ---- Calibrating the INA219 ----
  1. Open Serial Monitor. Each line shows Vraw (what the chip reports) and V (corrected).
  2. At two different voltages measure with a multimeter between
     the INA219 VIN- pin and GND, and note Vraw and the multimeter value.
  3. V_GAIN   = (true2 - true1) / (raw2 - raw1)
     V_OFFSET = true1 - V_GAIN * raw1
  4. Current: put a multimeter in series once and set I_GAIN = multimeter / shown value.
*/

#include <Wire.h>
#include <Adafruit_INA219.h>

// ----- Pins -----
#define SDA_PIN 21
#define SCL_PIN 22
const int MOSFET_PIN = 16;            // IRLZ44N gate (through your gate resistors)

// ----- INA219 -----
const uint8_t INA219_ADDR = 0x40;
Adafruit_INA219 ina219(INA219_ADDR);

// Config register: 32 V range, gain /8 (+-320 mV), 12-bit with 128-sample
// hardware averaging on BOTH bus and shunt, continuous mode.  (~68 ms per channel)
const uint16_t INA219_CONFIG_AVG128 = 0x3FFF;

// ----- Voltage limits (the only protection) -----
const float VOLT_MIN   = 3.0;         // cut if V <= this
const float VOLT_MAX   = 4.2;         // cut if V >= this
const float HYSTERESIS = 0.05;        // restore only when 50 mV inside the window

// ----- Measurement calibration (see header) -----
const float V_GAIN   = 1.000;
const float V_OFFSET = 0.000;         // volts
const float I_GAIN   = 1.000;
float iZeroOffset_mA = 0.0;           // measured automatically at start-up
const float ZERO_OFFSET_LIMIT_MA = 30.0;  // ignore auto-zero if it looks like real current

// ----- PWM (LEDC) -----
const int PWM_FREQ = 1000;            // 1 kHz
const int PWM_RES  = 10;              // 10-bit (0..1023)
const int PWM_MAX  = (1 << PWM_RES) - 1;

// ----- Soft-start ramp (%) -----
const int rampSteps[] = {10, 20, 40, 60, 80, 100};
const int rampCount = sizeof(rampSteps) / sizeof(rampSteps[0]);

// ----- Timing -----
const unsigned long STEP_SETTLE_MS = 500;   // > 2 INA219 conversion cycles
const unsigned long LOOP_MS = 800;

// ----- State -----
bool mosfetOn = false;
int currentPwmPercent = 0;
float rawBusV = 0.0;                  // last uncorrected voltage, for calibration

// ---------------------------------------------------------------
// MOSFET control
// ---------------------------------------------------------------
void setPwmPercent(int pct) {
  if (pct <= 0) {
    ledcWrite(MOSFET_PIN, 0);
    currentPwmPercent = 0;
  } else if (pct >= 100) {
    ledcWrite(MOSFET_PIN, PWM_MAX);
    currentPwmPercent = 100;
  } else {
    ledcWrite(MOSFET_PIN, map(pct, 0, 100, 0, PWM_MAX));
    currentPwmPercent = pct;
  }
}

void mosfetCut() {
  setPwmPercent(0);
  mosfetOn = false;
}

// ---------------------------------------------------------------
// INA219 helpers
// ---------------------------------------------------------------
bool inaPresent() {
  Wire.beginTransmission(INA219_ADDR);
  return Wire.endTransmission() == 0;
}

void inaWriteConfig(uint16_t value) {
  Wire.beginTransmission(INA219_ADDR);
  Wire.write(0x00);                       // configuration register
  Wire.write((value >> 8) & 0xFF);
  Wire.write(value & 0xFF);
  Wire.endTransmission();
}

float readVoltage() {
  rawBusV = ina219.getBusVoltage_V();     // voltage at VIN- relative to GND
  return rawBusV * V_GAIN + V_OFFSET;
}

float readCurrent_mA() {
  return (ina219.getCurrent_mA() - iZeroOffset_mA) * I_GAIN;
}

// With the MOSFET OFF no current flows, so whatever the INA219 shows is its offset.
void measureCurrentZero() {
  const int N = 10;
  float sum = 0.0;
  for (int i = 0; i < N; ++i) {
    sum += ina219.getCurrent_mA();
    delay(150);                           // new averaged result every ~136 ms
  }
  float off = sum / N;
  if (fabs(off) <= ZERO_OFFSET_LIMIT_MA) {
    iZeroOffset_mA = off;
    Serial.printf("Current zero offset = %.2f mA\n", iZeroOffset_mA);
  } else {
    iZeroOffset_mA = 0.0;
    Serial.printf("Zero offset %.1f mA looks like real current - not applied\n", off);
  }
}

void printStatus(float v, float i_mA) {
  Serial.printf("Vraw=%.3f V  V=%.3f V  I=%.1f mA  STATE=%s  PWM=%d%%\n",
                rawBusV, v, i_mA, mosfetOn ? "ON" : "CUT", currentPwmPercent);
}

// ---------------------------------------------------------------
// Soft-start: returns true if the ramp finished at 100 %
// ---------------------------------------------------------------
bool softStartRamp() {
  for (int i = 0; i < rampCount; ++i) {
    setPwmPercent(rampSteps[i]);
    delay(STEP_SETTLE_MS);

    float v = readVoltage();
    float c = readCurrent_mA();
    Serial.printf("Ramp %3d%%  Vraw=%.3f V  V=%.3f V  I=%.1f mA\n",
                  rampSteps[i], rawBusV, v, c);

    if (v <= VOLT_MIN || v >= VOLT_MAX) {
      Serial.println("Voltage out of range during ramp -> CUT");
      mosfetCut();
      return false;
    }
  }
  mosfetOn = true;
  Serial.println("Soft-start complete: FULL ON");
  return true;
}

// ---------------------------------------------------------------
void setup() {
  Serial.begin(115200);
  delay(100);

  // Gate low first so the charger starts OFF
  pinMode(MOSFET_PIN, OUTPUT);
  digitalWrite(MOSFET_PIN, LOW);
  ledcAttach(MOSFET_PIN, PWM_FREQ, PWM_RES);
  mosfetCut();

  Wire.begin(SDA_PIN, SCL_PIN);

  if (!ina219.begin()) {
    Serial.println("INA219 not found - charger stays CUT");
  } else {
    ina219.setCalibration_32V_2A();       // 0.1 ohm shunt module, 100 uA/bit
    inaWriteConfig(INA219_CONFIG_AVG128); // heavy hardware averaging, less noise
    delay(300);                           // let the first averaged conversion finish
    measureCurrentZero();                 // MOSFET is OFF here
  }
}

void loop() {
  // Fail-safe: no INA219 = no charging
  if (!inaPresent()) {
    mosfetCut();
    Serial.println("INA219 not responding -> MOSFET CUT");
    delay(LOOP_MS);
    return;
  }

  float busV   = readVoltage();
  float cur_mA = readCurrent_mA();

  // 1) Hard voltage window
  if (busV <= VOLT_MIN || busV >= VOLT_MAX) {
    if (mosfetOn) Serial.println("Voltage outside 3-4.2 V -> MOSFET CUT");
    mosfetCut();
    printStatus(busV, cur_mA);
    delay(LOOP_MS);
    return;
  }

  // 2) Currently cut: restart only when safely inside the window
  if (!mosfetOn) {
    if (busV > (VOLT_MIN + HYSTERESIS) && busV < (VOLT_MAX - HYSTERESIS)) {
      Serial.println("Voltage OK -> starting soft-start ramp");
      softStartRamp();
    } else {
      printStatus(busV, cur_mA);
      Serial.println("Voltage not in restore window - remaining CUT");
      delay(LOOP_MS);
    }
    return;
  }

  // 3) Normal charging
  printStatus(busV, cur_mA);
  delay(LOOP_MS);
}