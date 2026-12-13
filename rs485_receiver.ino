HardwareSerial RS485Serial(2);

void setup() {
  Serial.begin(115200);

  // RX=16, TX=17
  RS485Serial.begin(9600, SERIAL_8N1, 16, 17);

  Serial.println("RS485 Receiver Started");
}

void loop() {

  while (RS485Serial.available()) {
    String data = RS485Serial.readStringUntil('\n');

    Serial.print("Received: ");
    Serial.println(data);
  }
}