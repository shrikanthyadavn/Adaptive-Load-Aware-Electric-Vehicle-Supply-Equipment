#include <Wire.h>
#include <Adafruit_INA219.h>

#define SDA_PIN 21
#define SCL_PIN 22

#define BRIDGE_DROP_V   1.4f         // 0.7 V + 0.7 V across the full-bridge rectifier
#define SQRT2           1.41421356f
#define FORM_FACTOR     1.11072073f  // pi / (2*sqrt(2)), full-wave rectified sine

// ----- Algorithm: building power budget -----
#define BUILDING_LIMIT_W 75.0f       // building load threshold (75 W)

Adafruit_INA219 ina219(0x40);
HardwareSerial RS485Serial(2);

void setup()
{
    Serial.begin(115200);
    Wire.begin(SDA_PIN, SCL_PIN);

    if (!ina219.begin())
    {
        Serial.println("INA219 NOT FOUND!");
        while (1);
    }

    ina219.setCalibration_32V_2A();

    // RS485
    RS485Serial.begin(9600, SERIAL_8N1, 16, 17);

    Serial.println("BUILDING LOAD NODE STARTED");
}

void loop()
{
    float busVoltage   = ina219.getBusVoltage_V();
    float shuntVoltage = ina219.getShuntVoltage_mV();
    float current_mA   = ina219.getCurrent_mA();

    float loadVoltage = busVoltage + (shuntVoltage / 1000.0);
    float power_mW    = loadVoltage * current_mA;

    float current_A = current_mA / 1000.0;
    float power_W   = loadVoltage * current_A;

    // DC side (measured by INA219)
    float VDC = loadVoltage;
    float IDC = current_A;
    float PDC = power_W;

    // Reverse conversion to AC input side
    float VAC = (VDC + BRIDGE_DROP_V) / SQRT2;
    float IAC = IDC * FORM_FACTOR;
    float PAC = VAC * IAC;

    // ---------- ALGORITHM: available power for chargers ----------
    float buildingW = (PDC > 0.0f) ? PDC : 0.0f;
    float availW    = BUILDING_LIMIT_W - buildingW;
    if (availW < 0.0f) availW = 0.0f;
    float availPct  = (availW / BUILDING_LIMIT_W) * 100.0f;

    // Send to charger nodes (format unchanged)
    String data =
        String(loadVoltage, 3) + "," +
        String(current_A, 3) + "," +
        String(power_W, 3);

    RS485Serial.println(data);

    // Print all values with labels
    Serial.printf(
        "VDC=%.3fV  IDC=%.3fA  PDC=%.3fW  ||  VAC=%.3fV  IAC=%.3fA  PAC=%.3fW  ||  AVAIL=%.2fW (%.0f%% free of %.0fW)\n",
        VDC, IDC, PDC,
        VAC, IAC, PAC,
        availW, availPct, BUILDING_LIMIT_W
    );

    delay(1000);
}