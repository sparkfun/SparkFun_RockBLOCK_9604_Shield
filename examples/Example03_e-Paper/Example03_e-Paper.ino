/*
  SparkFun RockBLOCK 9604 Shield - Example03_e-Paper

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example:
    * Drives EXT_CS_1 and EXT_CS_2 high (deselects the external SPI devices)
    * Drives SD_CS high (deselects the microSD card, which shares the SPI bus)
    * Drives VP_EN high (enables the 3.3V_P peripheral power zone - which powers the e-Paper display)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G, RGB_B and BUZZER are outputs
      (all driven low) and all other expander pins are inputs
    * Displays four lines of "Lorem ipsum" placeholder text on the e-Paper display, using the 10x20 font
    * Places the e-Paper display into deep sleep

  The GoodDisplay GDEM0097T61 0.97" (184x88 pixels, SSD1680) e-Paper display is used in its rotated
  (landscape) orientation. The text utilities are in EPaperText.h:
    * The text is held in a simple 2D char array: four lines of up to 18 characters
    * ePaper.printf() scrolls the bottom three lines up by one (erasing the top line),
      then prints to the bottom line
    * ePaper.clearScreen() does a quick erase of the four lines

  Requires:
    * SparkFun SSD168x Library v1.0.0 or later
      http://librarymanager/All#SparkFun_SSD168x_Library
    * SparkFun I2C Expander Arduino Library v1.0.3 or later (adds 16-bit PCA9555/TCA9555 support)
      http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port)
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)

  Open the Serial Monitor at 115200 baud to see the output.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <SPI.h>
#include <Wire.h>
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
#include <SparkFun_SSD168x_Library.h>              // Click here to get the library: http://librarymanager/All#SparkFun_SSD168x_Library
#include "EPaperText.h"

// ESP32-S3 GPIO connections
const int EXT_CS_1 = 1; // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2; // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;    // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
const int EP_BUSY = 5;  // e-Paper BUSY
const int EP_RES = 6;   // e-Paper RES# (reset)
const int EP_DC = 7;    // e-Paper D/C# (data / command)
const int I2C_SDA = 8;  // SDA
const int I2C_SCL = 9;  // SCL
const int SD_CS = 10;   // microSD CS# - shares the SPI bus
const int SPI_PICO = 11; // SPI PICO (MOSI)
const int SPI_SCLK = 12; // SPI SCLK
const int SPI_POCI = 13; // SPI POCI (MISO) - used by the microSD card
const int EP_CS = 15;   // e-Paper CS# (chip select)

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_BUZZER = 8; // P10
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15
const uint8_t EXP_NUM_PINS = 16;

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

EPaperText ePaper;

// Configure a pin as an output and drive it high
void pinOutputHigh(int pin)
{
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
}

void setup()
{
  // Deselect all of the devices on the shared SPI bus
  pinOutputHigh(EXT_CS_1);
  pinOutputHigh(EXT_CS_2);
  pinOutputHigh(SD_CS);
  pinOutputHigh(EP_CS);

  // Enable peripheral power - the e-Paper display is powered by 3.3V_P
  pinOutputHigh(VP_EN);
  delay(100); // Let the power stabilize

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example03_e-Paper");

  // TCA9555: RGB_R, RGB_G, RGB_B and BUZZER outputs, driven low. All other pins inputs
  Wire.begin(I2C_SDA, I2C_SCL);
  if (io.begin(TCA9555_ADDRESS, Wire) == false)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  for (uint8_t pin = 0; pin < EXP_NUM_PINS; pin++)
  {
    if ((pin == EXP_BUZZER) || (pin == EXP_RGB_R) || (pin == EXP_RGB_G) || (pin == EXP_RGB_B))
    {
      io.digitalWrite(pin, LOW); // Set the level before making the pin an output
      io.pinMode(pin, OUTPUT);
    }
    else
      io.pinMode(pin, INPUT);
  }
  Serial.println("TCA9555 configured");

  // Start SPI and the e-Paper display. begin() performs a full update which clears the display
  SPI.begin(SPI_SCLK, SPI_POCI, SPI_PICO);
  if (ePaper.begin(EP_CS, EP_DC, EP_RES, EP_BUSY) == false)
  {
    Serial.println("e-Paper begin failed. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("e-Paper begin success");

  // Print all four lines, then send them to the display with a single (full) update.
  // Each printf scrolls the lines up by one, so the first line printed ends up at the top
  ePaper.setAutoUpdate(false);
  ePaper.printf("Lorem ipsum dolor");
  ePaper.printf("sit amet, consec-");
  ePaper.printf("tetur adipiscing");
  ePaper.printf("elit, sed do...");

  unsigned long startTime = millis();
  if (ePaper.update())
    Serial.printf("Display update took %lums\r\n", millis() - startTime);
  else
    Serial.println("Display update timed out");

  // Place the display into deep sleep. The text stays on the display with no power
  ePaper.deepSleep();
  Serial.println("e-Paper display is in deep sleep");
}

void loop()
{
}
