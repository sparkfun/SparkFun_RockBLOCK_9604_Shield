/*
  SparkFun RockBLOCK 9604 Shield - Example07_IO

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the IO connections:
    * The 6-way JST IO connector (J2):
        * pin 1 : 3.3V (3.3V_A - always on)
        * pin 2 : ADC  - ESP32-S3 GPIO14 (read here as a digital input: IO14)
        * pin 3 : IO6  - TCA9555 port expander P06
        * pin 4 : IO7  - TCA9555 port expander P07
        * pin 5 : IO17 - TCA9555 port expander P17
        * pin 6 : GND
    * The GPIO header: ESP32-S3 GPIO47 and GPIO48

  Once per second, it reads all six pins and prints their state - H (digital high) or L (digital low) -
  to the Serial Monitor and to the e-Paper display:

      IO14 : H  IO47 : H
      IO6  : L  IO48 : L
      IO7  : H
      IO17 : L

  Pull-ups: IO6, IO7 and IO17 are held high by the TCA9555 internal 100k pull-ups. GPIO14, GPIO47 and
  GPIO48 have no pull-ups on the Shield, so the ESP32-S3 internal pull-ups are enabled. So every pin
  reads H when nothing is connected, and L when it is connected to GND. To test: connect each pin to
  GND (pin 6 of the JST connector) in turn and check that it changes from H to L.

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. Each second, the four lines are printed with
  ePaper.printf (which scrolls them up into place, and echoes them to the Serial Monitor), then sent to
  the display with a single update.
  The display is cleared with a full update first. All later updates are partial updates.
  The display is placed into deep sleep after each update. The next update wakes it automatically.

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
const int EXT_CS_1 = 1;  // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2;  // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;     // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
const int EP_BUSY = 5;   // e-Paper BUSY
const int EP_RES = 6;    // e-Paper RES# (reset)
const int EP_DC = 7;     // e-Paper D/C# (data / command)
const int I2C_SDA = 8;   // SDA
const int I2C_SCL = 9;   // SCL
const int SD_CS = 10;    // microSD CS# - shares the SPI bus
const int SPI_PICO = 11; // SPI PICO (MOSI)
const int SPI_SCLK = 12; // SPI SCLK
const int SPI_POCI = 13; // SPI POCI (MISO) - used by the microSD card
const int EP_CS = 15;    // e-Paper CS# (chip select)

// The pins being tested - ESP32-S3 GPIO
const int IO14 = 14; // ADC - 6-way JST IO connector pin 2
const int IO47 = 47; // GPIO header
const int IO48 = 48; // GPIO header

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_IO6 = 6;    // P06 - 6-way JST IO connector pin 3
const uint8_t EXP_IO7 = 7;    // P07 - 6-way JST IO connector pin 4
const uint8_t EXP_BUZZER = 8; // P10
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15
const uint8_t EXP_IO17 = 15;  // P17 - 6-way JST IO connector pin 5
const uint8_t EXP_NUM_PINS = 16;

const unsigned long UPDATE_INTERVAL_MS = 1000; // Read, print and update the display once per second

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

EPaperText ePaper;

// Configure a pin as an output and drive it high
void pinOutputHigh(int pin)
{
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
}

char levelChar(bool high)
{
  return high ? 'H' : 'L';
}

void setup()
{
  // Deselect all of the devices on the shared SPI bus
  pinOutputHigh(EXT_CS_1);
  pinOutputHigh(EXT_CS_2);
  pinOutputHigh(SD_CS);
  pinOutputHigh(EP_CS);

  // The pins being tested: inputs with the internal pull-ups enabled (there are no pull-ups on the Shield)
  pinMode(IO14, INPUT_PULLUP);
  pinMode(IO47, INPUT_PULLUP);
  pinMode(IO48, INPUT_PULLUP);

  // Enable peripheral power - the e-Paper display is powered by 3.3V_P
  pinOutputHigh(VP_EN);
  delay(100); // Let the power stabilize

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example07_IO");

  // TCA9555: RGB_R, RGB_G, RGB_B and BUZZER outputs, driven low. All other pins (including IO6, IO7 and IO17) inputs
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

  // Start SPI and the e-Paper display
  SPI.begin(SPI_SCLK, SPI_POCI, SPI_PICO);
  if (ePaper.begin(EP_CS, EP_DC, EP_RES, EP_BUSY) == false)
  {
    Serial.println("e-Paper begin failed. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("e-Paper begin success");

  // Clear the screen with a full update. This also sets the background for the partial updates
  ePaper.clearScreen();
  ePaper.deepSleep();

  // From now on: partial updates, and send all four lines to the display with a single update()
  ePaper.setPartialUpdates(true);
  ePaper.setAutoUpdate(false);
}

void loop()
{
  static unsigned long lastUpdate = 0;
  static bool firstUpdate = true;

  if (!firstUpdate && ((millis() - lastUpdate) < UPDATE_INTERVAL_MS))
  {
    delay(1);
    return;
  }
  lastUpdate = millis();
  firstUpdate = false;

  // Read the pins
  bool io14 = (digitalRead(IO14) == HIGH);
  bool io47 = (digitalRead(IO47) == HIGH);
  bool io48 = (digitalRead(IO48) == HIGH);

  uint16_t expander;
  if (io.read16(&expander) != PCA95XX_ERROR_SUCCESS)
  {
    Serial.println("TCA9555 read failed");
    return;
  }
  bool io6 = (expander & (1 << EXP_IO6)) != 0;
  bool io7 = (expander & (1 << EXP_IO7)) != 0;
  bool io17 = (expander & (1 << EXP_IO17)) != 0;

  // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
  // Each line is also echoed to the Serial Monitor
  ePaper.printf("IO14 : %c  IO47 : %c", levelChar(io14), levelChar(io47));
  ePaper.printf("IO6  : %c  IO48 : %c", levelChar(io6), levelChar(io48));
  ePaper.printf("IO7  : %c", levelChar(io7));
  ePaper.printf("IO17 : %c", levelChar(io17));
  Serial.println();

  // Send the four lines to the display (partial update), then deep sleep
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}
