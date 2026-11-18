/*
  SparkFun RockBLOCK 9604 Shield - Example01_Blink

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example:
    * Drives EXT_CS_1 and EXT_CS_2 high (deselects any external SPI devices)
    * Drives VP_EN low (disables the 3.3V_P peripheral power zone)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G and RGB_B are outputs
      and all other expander pins are inputs
    * Cycles the RGB LED through Off-Red-Green-Blue-Yellow-Magenta-Cyan-White,
      dwelling on each color for 1 second, forever

  The RGB LED (D1) is common-cathode. Each anode is driven directly by a TCA9555 pin through
  a current-limiting resistor. Drive the pin HIGH to illuminate that color.
  The TCA9555 and the LED are powered by the always-on 3.3V_A rail, so the LED works with
  peripheral power (VP_EN) disabled.

  Requires:
    * SparkFun I2C Expander Arduino Library v1.0.3 or later (adds 16-bit PCA9555/TCA9555 support)
      http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port)
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)

  Open the Serial Monitor at 115200 baud to see the output.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <Wire.h>
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

// ESP32-S3 GPIO connections
const int EXT_CS_1 = 1; // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2; // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;    // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
const int I2C_SDA = 8;  // SDA
const int I2C_SCL = 9;  // SCL

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15
const uint8_t EXP_NUM_PINS = 16;

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

// The color sequence
typedef struct
{
  const char *name;
  bool red;
  bool green;
  bool blue;
} rgbColor_t;

const rgbColor_t colors[] = {
    {"Off", false, false, false},
    {"Red", true, false, false},
    {"Green", false, true, false},
    {"Blue", false, false, true},
    {"Yellow", true, true, false},
    {"Magenta", true, false, true},
    {"Cyan", false, true, true},
    {"White", true, true, true},
};
const size_t numColors = sizeof(colors) / sizeof(colors[0]);

void setRGB(bool red, bool green, bool blue)
{
  io.digitalWrite(EXP_RGB_R, red ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_G, green ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_B, blue ? HIGH : LOW);
}

void setup()
{
  // Deselect the external SPI devices
  pinMode(EXT_CS_1, OUTPUT);
  digitalWrite(EXT_CS_1, HIGH);
  pinMode(EXT_CS_2, OUTPUT);
  digitalWrite(EXT_CS_2, HIGH);

  // Disable peripheral power
  pinMode(VP_EN, OUTPUT);
  digitalWrite(VP_EN, LOW);

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example01_Blink");

  Wire.begin(I2C_SDA, I2C_SCL);

  if (io.begin(TCA9555_ADDRESS, Wire) == false)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("TCA9555 detected");

  // Leave all other expander pins set to input
  for (uint8_t pin = 0; pin < EXP_NUM_PINS; pin++)
  {
    if ((pin != EXP_RGB_R) && (pin != EXP_RGB_G) && (pin != EXP_RGB_B))
      io.pinMode(pin, INPUT);
  }

  // The TCA9555 Output Port registers power up as 0xFF (all high).
  // Set the RGB outputs low before changing the pins to outputs, so the LED doesn't flash white
  setRGB(false, false, false);
  io.pinMode(EXP_RGB_R, OUTPUT);
  io.pinMode(EXP_RGB_G, OUTPUT);
  io.pinMode(EXP_RGB_B, OUTPUT);
}

void loop()
{
  for (size_t i = 0; i < numColors; i++)
  {
    Serial.println(colors[i].name);
    setRGB(colors[i].red, colors[i].green, colors[i].blue);
    delay(1000);
  }
}
