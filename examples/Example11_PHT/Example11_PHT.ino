/*
  SparkFun RockBLOCK 9604 Shield - Example11_PHT

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the MS8607 Pressure, Humidity and Temperature (PHT) sensor (U1).

  The MS8607 is on the main I2C bus (SDA GPIO8, SCL GPIO9), with the TCA9555 port expander.
  It is two sensors in one package, at two I2C addresses:
    * 0x76 : pressure and temperature
    * 0x40 : humidity
  It is powered from the 3.3V_A rail, so it is always powered when the ESP32-S3 is.

  The SparkFun PHT MS8607 Arduino Library is used to read the sensor:
    * begin() checks that both sensors are connected and reads the pressure sensor calibration (PROM)
    * set_humidity_resolution(MS8607_humidity_resolution_12b) selects the highest humidity resolution
    * disable_heater() makes sure the humidity sensor heater is off
    * read_temperature_pressure_humidity() reads all three values in one measurement.
      (getPressure(), getTemperature() and getHumidity() can be used instead, but each starts a new
      measurement if its value has already been read)

  Once per second, the pressure, humidity and temperature are printed to the Serial Monitor and to the
  e-Paper display, in this form:

      P: PPPP.PPP mbar
      H: HH %RH
      T: sTT.T degC

  where 's' is the sign: '' (nothing) or '-'. The values are not zero-padded.
  Note: the MS8607 pressure resolution is 0.01 mbar, so the third decimal place is always 0.
  The humidity is rounded to the nearest whole %RH, and limited to 0 - 100 %RH.

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. The three lines are printed at the top of the
  display; the fourth line is blank. The display is cleared with a full update first. All later updates
  are partial updates. The display is placed into deep sleep between updates.

  Requires:
    * SparkFun PHT MS8607 Arduino Library v1.0.5 or later
      http://librarymanager/All#SparkFun_PHT_MS8607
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
#include <SparkFun_PHT_MS8607_Arduino_Library.h>   // Click here to get the library: http://librarymanager/All#SparkFun_PHT_MS8607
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
const int I2C_SDA = 8;   // SDA - main I2C bus (TCA9555, MS8607)
const int I2C_SCL = 9;   // SCL - main I2C bus (TCA9555, MS8607)
const int SD_CS = 10;    // microSD CS# - shares the SPI bus
const int SPI_PICO = 11; // SPI PICO (MOSI)
const int SPI_SCLK = 12; // SPI SCLK
const int SPI_POCI = 13; // SPI POCI (MISO) - used by the microSD card
const int EP_CS = 15;    // e-Paper CS# (chip select)

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_BUZZER = 8; // P10
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15
const uint8_t EXP_NUM_PINS = 16;

const unsigned long READ_INTERVAL_MS = 1000; // Read the sensor and update the display once per second

MS8607 pht; // The MS8607 PHT sensor

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

EPaperText ePaper;

unsigned long lastReadTime;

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

  // Enable peripheral power - for the e-Paper display. (The MS8607 is powered from 3.3V_A)
  pinOutputHigh(VP_EN);
  delay(100); // Let the power stabilize

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example11_PHT");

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

  // Start the MS8607: check both sensors are connected (0x76 and 0x40) and read the pressure calibration
  if (pht.begin(Wire) == false)
  {
    Serial.println("MS8607 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }

  // Configure the humidity sensor: 12-bit resolution, heater off
  if ((pht.set_humidity_resolution(MS8607_humidity_resolution_12b) != MS8607_status_ok) ||
      (pht.disable_heater() != MS8607_status_ok))
  {
    Serial.println("MS8607 humidity sensor configuration failed. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("MS8607 configured");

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

  lastReadTime = millis() - READ_INTERVAL_MS; // Read straight away
}

void loop()
{
  if ((millis() - lastReadTime) < READ_INTERVAL_MS)
  {
    delay(10);
    return;
  }
  lastReadTime += READ_INTERVAL_MS;
  if ((millis() - lastReadTime) >= READ_INTERVAL_MS) // If we have fallen behind, start again from now
    lastReadTime = millis();

  // Read the temperature (degC), pressure (mbar) and humidity (%RH) in one measurement
  float temperature, pressure, humidity;
  enum MS8607_status status = pht.read_temperature_pressure_humidity(&temperature, &pressure, &humidity);
  if (status != MS8607_status_ok)
  {
    Serial.print("MS8607 read failed. Error code: ");
    Serial.println((int)status);
    return; // Try again in one second
  }

  // Humidity: rounded to the nearest whole %RH, limited to 0 - 100 %RH
  long humidityRounded = lroundf(humidity);
  if (humidityRounded < 0)
    humidityRounded = 0;
  if (humidityRounded > 100)
    humidityRounded = 100;

  // Temperature: rounded to 0.1 degC. Printed as sign ('' or '-'), whole degrees and tenths,
  // so that small negative values print as "0.0", not "-0.0"
  long tenths = lroundf(temperature * 10.0f);
  const char *tempSign = (tenths < 0) ? "-" : "";
  unsigned long tenthsMagnitude = (unsigned long)labs(tenths);

  // Print the lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
  // Each line is also echoed to the Serial Monitor. The fourth line is blank - it separates the readings
  // in the Serial Monitor
  ePaper.printf("P: %.3f mbar", pressure);
  ePaper.printf("H: %ld %%RH", humidityRounded);
  ePaper.printf("T: %s%lu.%lu degC", tempSign, tenthsMagnitude / 10, tenthsMagnitude % 10);
  ePaper.printf("%s", "");

  // Send the four lines to the display (partial update), then deep sleep
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}
