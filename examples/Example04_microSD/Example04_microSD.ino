/*
  SparkFun RockBLOCK 9604 Shield - Example04_microSD

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example expands on Example03_e-Paper. It:
    * Drives EXT_CS_1, EXT_CS_2 and SD_CS high (deselects the SPI devices)
    * Drives VP_EN high (enables the 3.3V_P peripheral power zone - which powers the e-Paper display and microSD card)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G, RGB_B and BUZZER are outputs
      (all driven low) and all other expander pins are inputs
    * Clears the e-Paper display with a full update. All later updates are partial updates:
      faster, and without the black-white reversals of a full update
    * Updating the display at 1 line per second:
        * Reads SD_DET. If no card is inserted (SD_DET is low), prints "No card inserted".
          The check repeats every second until a card is inserted
        * Mounts the card and lists the names of the files in the root folder (folders end with '/')
        * Prints the used space and the free space on the card, in Bytes
    * Places the e-Paper display into deep sleep after each line is printed
    * If the card is removed, the example goes back to checking for a card every second

  The microSD card and the e-Paper display share the SPI bus. Each has its own chip select.
  The file names are listed with the standard arduino-esp32 SD library. Names longer than 18
  characters are truncated on the display.

  The text utilities are in EPaperText.h - see Example03_e-Paper.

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
#include <SD.h>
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
const int SD_DET = 42;   // microSD card detect: high when a card is inserted (10k pull-down)

const uint32_t SD_SPI_HZ = 4000000; // microSD SPI clock

const unsigned long LINE_INTERVAL_MS = 1000; // Print 1 line per second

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

// What the example is doing
typedef enum
{
  STATE_WAIT_FOR_CARD = 0, // Check SD_DET every second. Mount the card when it is inserted
  STATE_LIST_FILES,        // Print the root folder file names, one per second
  STATE_PRINT_USED,        // Print the used space
  STATE_PRINT_FREE,        // Print the free space
  STATE_DONE               // All done. Wait for the card to be removed
} sdState_t;

sdState_t sdState = STATE_WAIT_FOR_CARD;
File rootFolder;
uint64_t usedBytes = 0;
uint64_t totalBytes = 0;

// Configure a pin as an output and drive it high
void pinOutputHigh(int pin)
{
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
}

bool cardInserted()
{
  return (digitalRead(SD_DET) == HIGH);
}

// Release the card - after it has been removed
void releaseCard()
{
  if (rootFolder)
    rootFolder.close();
  SD.end();
}

// Work out the next line to print. Returns false if there is nothing to print
bool getNextLine(char *line, size_t lineSize)
{
  // Has the card been removed?
  if ((sdState != STATE_WAIT_FOR_CARD) && !cardInserted())
  {
    releaseCard();
    sdState = STATE_WAIT_FOR_CARD;
  }

  while (true)
  {
    switch (sdState)
    {
    case STATE_WAIT_FOR_CARD:
      if (!cardInserted())
      {
        snprintf(line, lineSize, "No card inserted");
        return true;
      }
      if (!SD.begin(SD_CS, SPI, SD_SPI_HZ))
      {
        SD.end();
        snprintf(line, lineSize, "Card mount failed"); // Try again in one second
        return true;
      }
      rootFolder = SD.open("/");
      if ((!rootFolder) || (!rootFolder.isDirectory()))
      {
        releaseCard();
        snprintf(line, lineSize, "Can't open root"); // Try again in one second
        return true;
      }
      sdState = STATE_LIST_FILES;
      snprintf(line, lineSize, "Files:");
      return true;

    case STATE_LIST_FILES:
    {
      File file = rootFolder.openNextFile();
      if (file)
      {
        snprintf(line, lineSize, "%s%s", file.name(), file.isDirectory() ? "/" : "");
        file.close();
        return true;
      }
      rootFolder.close(); // No more files
      sdState = STATE_PRINT_USED;
      break; // Go round again and print the used space
    }

    case STATE_PRINT_USED:
      // usedBytes() scans the FAT, which can take a while on a large card. Read it once
      usedBytes = SD.usedBytes();
      totalBytes = SD.totalBytes();
      snprintf(line, lineSize, "Used %llu B", (unsigned long long)usedBytes);
      sdState = STATE_PRINT_FREE;
      return true;

    case STATE_PRINT_FREE:
      snprintf(line, lineSize, "Free %llu B", (unsigned long long)(totalBytes - usedBytes));
      sdState = STATE_DONE;
      return true;

    case STATE_DONE:
    default:
      return false;
    }
  }
}

void setup()
{
  // Deselect all of the devices on the shared SPI bus
  pinOutputHigh(EXT_CS_1);
  pinOutputHigh(EXT_CS_2);
  pinOutputHigh(SD_CS);
  pinOutputHigh(EP_CS);

  pinMode(SD_DET, INPUT); // External 10k pull-down

  // Enable peripheral power - the e-Paper display and microSD card are powered by 3.3V_P
  pinOutputHigh(VP_EN);
  delay(100); // Let the power stabilize

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example04_microSD");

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

  // Use partial updates from now on
  ePaper.setPartialUpdates(true);
}

void loop()
{
  static unsigned long lastLineTime = 0;
  static bool firstLine = true;

  // Pace the display updates at 1 line per second
  if (!firstLine && ((millis() - lastLineTime) < LINE_INTERVAL_MS))
  {
    delay(10);
    return;
  }

  char line[64];
  if (getNextLine(line, sizeof(line)))
  {
    lastLineTime = millis();
    firstLine = false;

    ePaper.printf("%s", line); // Scroll up, print on the bottom line, partial update (waits for the update to finish)
    ePaper.deepSleep();        // Deep sleep after each line
  }
  else
  {
    // Nothing to print. Check again (for card removal) in one second
    lastLineTime = millis();
  }
}
