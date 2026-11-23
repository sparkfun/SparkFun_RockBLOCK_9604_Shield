/*
  SparkFun RockBLOCK 9604 Shield - Example06_Serial1Loopback

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the Serial1 (TXD0 and RXD0) signals at the 4-way JST connector.
  Plug a 4-way JST cable into the connector; connect RX to TX; upload the example and open the
  Serial Monitor / Console. Anything you type should be echoed straight back in this loopback test.

  How it works:
    * Every character received from Serial (the native USB port) is sent to Serial1
    * Every character received from Serial1 is sent to Serial
    * With RX connected to TX at the JST connector, each character goes out on TXD0, comes straight
      back in on RXD0, and is sent back to the Serial Monitor
    * If nothing is echoed: check the RX-TX link. With the link removed, nothing should be echoed

  Connections:
    * TXD0 : ESP32-S3 GPIO43 - 4-way JST connector (J12) pin 2
    * RXD0 : ESP32-S3 GPIO44 - 4-way JST connector (J12) pin 3
    * GND  : 4-way JST connector (J12) pin 4
    Serial1 is started on these pins. (On the ESP32-S3, Serial1 defaults to other pins.)

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port) - this is required for this example
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)

  Open the Serial Monitor at 115200 baud.

  License: Please see LICENSE.md in the root of this repo for details.
*/

// ESP32-S3 GPIO connections
const int SERIAL1_TX = 43; // TXD0 - 4-way JST connector pin 2
const int SERIAL1_RX = 44; // RXD0 - 4-way JST connector pin 3

const unsigned long SERIAL1_BAUD = 115200;

void setup()
{
  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate

  Serial1.begin(SERIAL1_BAUD, SERIAL_8N1, SERIAL1_RX, SERIAL1_TX); // baud, config, RX pin, TX pin

  Serial.println("SparkFun RockBLOCK 9604 Shield - Example06_Serial1Loopback");
  Serial.println("Connect RX to TX at the 4-way JST connector. Anything you type should be echoed back");
}

void loop()
{
  // Serial (USB) -> Serial1 (TXD0)
  while (Serial.available())
    Serial1.write(Serial.read());

  // Serial1 (RXD0) -> Serial (USB)
  while (Serial1.available())
    Serial.write(Serial1.read());
}
