HardwareSerial RS485Serial(2);

void setup() {
  Serial.begin(115200);

  // RX=16, TX=17
  RS485Serial.begin(9600, SERIAL_8N1, 16, 17);

  Serial.println("RS485 Sender Started");
}

void loop() {

  RS485Serial.println("HELLO");

  Serial.println("Sent: HELLO");

  delay(1000);
}