/*
  SparkFun RockBLOCK 9604 Shield - Example09_SerialGNSS

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the UART0 / Serial1 signals (TXD0 and RXD0) at the 4-way JST connector (J12),
  using a u-blox GNSS module (e.g. a SparkFun MAX-M10S or ZED-F9P breakout) connected to that connector:

      J12 pin 1 : VCC  (3.3V_A by default. Jumper JP8 "VU" selects 5V instead) - to GNSS 3V3 (or 5V)
      J12 pin 2 : TXD0 (ESP32-S3 GPIO43)                                        - to GNSS RX
      J12 pin 3 : RXD0 (ESP32-S3 GPIO44)                                        - to GNSS TX
      J12 pin 4 : GND                                                           - to GNSS GND

  The GNSS UART1 baud rate is set by GNSS_BAUD: 38400 is the default for u-blox X20, F9 and M10 modules.
  Change it if your module uses a different baud rate.

  By default, u-blox modules output NMEA messages on UART1. This example turns NMEA off (in RAM only, so the
  change is lost when the GNSS is powered off) so that only UBX messages are sent - less data for the ESP32-S3
  to receive and process.

  This example replicates Example08_QwiicGNSS, but with the GNSS connected to Serial1 instead of Qwiic / I2C.

  Based on the GNSS v4 library PeriodicExample1, but using NAV-PVT instead of NAV-HPPOSLLH:
    * setAutoUBX("NAV", "PVT") makes NAV-PVT periodic ("automatic"): the GNSS sends it once per
      navigation interval, without being polled
    * getNAVPVT() is non-blocking. It returns true (once) when a fresh NAV-PVT message has arrived
    * The NAV-PVT fields are read inside the `if (getNAVPVT())` with the helper methods

  When NAV-PVT data is received, the time, date, latitude, longitude and altitude are printed to the
  Serial Monitor and to the e-Paper display, in this form:

      HH:MM:SS YY/MM/DD
      Lat sDD.DDDDDDDD
      Lon sDDD.DDDDDDDD
      Alt sMMMM.MMM

  where 's' is the sign: ' ' or '-'. The altitude is the height above mean sea level (hMSL), in metres.
  The time, date and year are zero-padded. The latitude, longitude and altitude are not.
  Note: NAV-PVT latitude and longitude have a resolution of 1e-7 degrees, so the 8th decimal place is always 0.
  Before the GNSS has a fix, the latitude and longitude are zero, the altitude is a small fixed value
  (e.g. -17.000), and the time and date are not valid until the GNSS has received them from the satellites.

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. The display is cleared with a full update first.
  All later updates are partial updates. The display is placed into deep sleep after each update.

  Requires:
    * SparkFun u-blox GNSS v4 Library v4.1.0 or later
      http://librarymanager/All#SparkFun_u-blox_GNSS_v4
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
#include <SparkFun_u-blox_GNSS_v4.h>               // Click here to get the library: http://librarymanager/All#SparkFun_u-blox_GNSS_v4
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
#include <SparkFun_SSD168x_Library.h>              // Click here to get the library: http://librarymanager/All#SparkFun_SSD168x_Library
#include "EPaperText.h"

// ESP32-S3 GPIO connections
const int EXT_CS_1 = 1;  // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2;  // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;     // VP_EN       : High enables the 3.3V_P peripheral power zone (e-Paper display)
const int EP_BUSY = 5;   // e-Paper BUSY
const int EP_RES = 6;    // e-Paper RES# (reset)
const int EP_DC = 7;     // e-Paper D/C# (data / command)
const int I2C_SDA = 8;   // SDA - main I2C bus (TCA9555)
const int I2C_SCL = 9;   // SCL - main I2C bus (TCA9555)
const int SD_CS = 10;    // microSD CS# - shares the SPI bus
const int SPI_PICO = 11; // SPI PICO (MOSI)
const int SPI_SCLK = 12; // SPI SCLK
const int SPI_POCI = 13; // SPI POCI (MISO) - used by the microSD card
const int EP_CS = 15;    // e-Paper CS# (chip select)
const int SERIAL1_TX = 43; // TXD0 - 4-way JST connector (J12) pin 2 - to GNSS RX
const int SERIAL1_RX = 44; // RXD0 - 4-way JST connector (J12) pin 3 - to GNSS TX

// GNSS UART1 baud rate. u-blox X20, F9 and M10 modules default to 38400 baud. Change this if required
const unsigned long GNSS_BAUD = 38400;

// Serial1 receive buffer size. The e-Paper update blocks the loop for a while: a large buffer
// holds the GNSS data until the loop can read it
const size_t SERIAL1_RX_BUFFER_SIZE = 2048;

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_BUZZER = 8; // P10
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15
const uint8_t EXP_NUM_PINS = 16;

SFE_UBLOX_GNSS_SERIAL myGNSS; // SFE_UBLOX_GNSS_SERIAL uses Serial (UART)

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

EPaperText ePaper;

// Configure a pin as an output and drive it high
void pinOutputHigh(int pin)
{
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
}

// Split a NAV-PVT latitude or longitude (degrees * 10^-7) into sign, whole degrees and 8 decimal places
void splitDegrees(int32_t degreesE7, char *sign, unsigned long *whole, unsigned long *decimals)
{
  *sign = (degreesE7 < 0) ? '-' : ' ';
  uint32_t magnitude = (degreesE7 < 0) ? (uint32_t)(-(int64_t)degreesE7) : (uint32_t)degreesE7;
  *whole = magnitude / 10000000UL;
  *decimals = (magnitude % 10000000UL) * 10UL; // 7 decimal places of data, shown as 8
}

void setup()
{
  // Deselect all of the devices on the shared SPI bus
  pinOutputHigh(EXT_CS_1);
  pinOutputHigh(EXT_CS_2);
  pinOutputHigh(SD_CS);
  pinOutputHigh(EP_CS);

  // Enable peripheral power - for the e-Paper display. (The GNSS is powered from J12 pin 1: 3.3V_A, which powers the ESP32-S3 too)
  pinOutputHigh(VP_EN);
  delay(100); // Let the power stabilize

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example09_SerialGNSS");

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

  // From now on: partial updates, and send all four lines to the display with a single update()
  ePaper.setPartialUpdates(true);
  ePaper.setAutoUpdate(false);

  // Start Serial1 on the J12 pins. (On the ESP32-S3, Serial1 defaults to other pins.)
  // setRxBufferSize must be called before begin
  Serial1.setRxBufferSize(SERIAL1_RX_BUFFER_SIZE);
  Serial1.begin(GNSS_BAUD, SERIAL_8N1, SERIAL1_RX, SERIAL1_TX); // baud, config, RX pin, TX pin

  // Connect to the u-blox GNSS on Serial1
  //myGNSS.enableDebugging(); // Uncomment this line to enable helpful debug messages on Serial
  while (myGNSS.begin(Serial1) == false)
  {
    Serial.println("u-blox GNSS not detected on Serial1. Please check the baud rate and the TX / RX connections. Retrying...");
    delay(1000);
  }
  Serial.println("u-blox GNSS connected");

  // Turn off NMEA on UART1 - only output UBX. VAL_LAYER_RAM: the change is lost when the GNSS is powered off
  myGNSS.setUART1Output(COM_TYPE_UBX, VAL_LAYER_RAM);

  // Enable periodic ("automatic") NAV-PVT messages on UART1
  myGNSS.setAutoUBX("NAV", "PVT");
}

void loop()
{
  // Because we called setAutoUBX("NAV", "PVT"), the library knows NAV-PVT messages will be arriving periodically.
  // getNAVPVT() does not poll. It returns true (once) when a fresh NAV-PVT message has arrived.
  // To ensure we are reading fresh data, read the NAV-PVT fields within the `if (getNAVPVT())`:
  if (myGNSS.getNAVPVT())
  {
    char latSign, lonSign;
    unsigned long latWhole, latDecimals, lonWhole, lonDecimals;
    splitDegrees(myGNSS.getLatitude(), &latSign, &latWhole, &latDecimals);
    splitDegrees(myGNSS.getLongitude(), &lonSign, &lonWhole, &lonDecimals);

    int32_t altitudeMM = myGNSS.getAltitudeMSL(); // Height above mean sea level in mm
    char altSign = (altitudeMM < 0) ? '-' : ' ';
    uint32_t altMagnitude = (altitudeMM < 0) ? (uint32_t)(-(int64_t)altitudeMM) : (uint32_t)altitudeMM;

    // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
    // Each line is also echoed to the Serial Monitor
    ePaper.printf("%02u:%02u:%02u %02u/%02u/%02u", (unsigned)myGNSS.getHour(), (unsigned)myGNSS.getMinute(),
                  (unsigned)myGNSS.getSecond(), (unsigned)(myGNSS.getYear() % 100), (unsigned)myGNSS.getMonth(),
                  (unsigned)myGNSS.getDay());
    ePaper.printf("Lat %c%lu.%08lu", latSign, latWhole, latDecimals);
    ePaper.printf("Lon %c%lu.%08lu", lonSign, lonWhole, lonDecimals);
    ePaper.printf("Alt %c%lu.%03lu", altSign, (unsigned long)(altMagnitude / 1000), (unsigned long)(altMagnitude % 1000));
    Serial.println();

    // Send the four lines to the display (partial update), then deep sleep
    if (!ePaper.update())
      Serial.println("Display update timed out");
    ePaper.deepSleep();
  }

  delay(50);
}
