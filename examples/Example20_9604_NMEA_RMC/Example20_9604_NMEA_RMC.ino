/*
  SparkFun RockBLOCK 9604 Shield - Example20_9604_NMEA_RMC

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests communication with the RockBLOCK 9604. The Shield must be mounted on the RockBLOCK 9604.

  It is a hybrid of Example09_SerialGNSS and NMEA_Example1_Callback_RMC from the SparkFun Iridium 9604 Library:
    * The ESP32-S3 talks to the 9604 on Serial1: TXD1 (GPIO17) to the 9604 TXDI, RXD1 (GPIO18) from the 9604 RXDO.
      These signals pass through the 74CBTLV1G125 bus switches (U2 and U16), which are enabled by RB_ISO
      (TCA9555 P16) being low
    * The 9604 has a built-in GNSS. The library turns it on (AT+UGPS) and enables the NMEA RMC message as an
      Unsolicited Result Code (AT+UGNMEA="RMC",1,2): +UUGNMEA: "$GNRMC,..."
    * The library calls rmcCallback() each time an RMC message arrives. The callback extracts the fields by name

  The RockBLOCK 9604 is powered from the Shield's 5V, through its own supercapacitor charger. The charger is
  enabled by RB_~CHG_EN (GPIO21) being low. The 9604 does not respond until the supercapacitors are charged,
  so this example waits 10 seconds before it turns the 9604 on.

  The 9604 does not always turn itself on when it is powered: e.g. if it was powered down with AT+CPWROFF
  (modulePowerOff(), as in the library's Satellite_Example5_Sleep) and the RockBLOCK supercapacitors kept it powered,
  it stays off until its PWR_ON pin is pulsed low. So, like Satellite_Example5_Sleep, this example calls
  modulePowerOn() to pulse PWR_ON, then waits 5 seconds for the 9604 to start, before it tries to begin
  communication. The library holds PWR_ON low for 200ms to turn the 9604 on. (Turning it off needs PWR_ON held
  low for 3.2s - powerOff().)

  The 9604 PWR_ON and RESET signals are driven through the TCA9555 port expander, not by ESP32-S3 GPIO pins.
  The library is given two callbacks (setPowerOnPinWriteCallback and setResetPinWriteCallback) which drive
  RB_PWR_ON_IN and RB_RESET. Driving either expander pin high asserts the 9604 signal (pulls it low, through a FET),
  so the callbacks invert the level the library asks for. This example uses modulePowerOn(). The callbacks also let
  you use powerOff() and hwReset() if you need to.

  This example:
    * Drives RB_~CHG_EN (GPIO21) high to disable the RockBLOCK supercapacitor charger
    * Starts the 9604 UART (Serial1) straight away, so TXD1 (RB_TXDI) idles high from the start
    * Drives VP_EN high to enable the peripheral power (for the e-Paper display)
    * Waits 1 second, then prints a welcome message
    * Clears the e-Paper display with a full update. All later updates are partial updates
    * Configures the TCA9555 port expander:
        * RGB_R, RGB_G, RGB_B and BUZZER: outputs, driven low (RGB LED and buzzer off)
        * RB_PWR_ON_IN (P11): output, driven low. (High would toggle the 9604 power)
        * RB_RESET (P12): output, driven low. (High would reset the 9604)
        * RB_ISO (P16): output, driven low - to connect the RockBLOCK 9604 signals to the ESP32-S3
      Each pin's level is set before it is made an output, so it does not glitch high
    * Drives RB_~CHG_EN low to enable the RockBLOCK supercapacitor charger
    * Passes the PWR_ON and RESET pin write callbacks to the library
    * Prints "Waiting 10 secs" (e-Paper display and console), and waits 10 seconds for the supercapacitors to charge
    * Prints "Power on 9604" (e-Paper display and console), calls modulePowerOn() to pulse PWR_ON, and waits 5 seconds
    * Prints "Begin 9604 comms" (e-Paper display and console)
    * Tries to begin communication with the 9604 until it responds. After every 10 failed attempts, it calls
      modulePowerOn() again and waits 5 seconds - in case the supercapacitors were not charged at the first pulse
    * Turns the 9604 GNSS on, enables the NMEA RMC message as a URC, and registers the RMC callback
    * Each time an RMC message arrives, prints its status, then the time, date, latitude and longitude, on the
      Serial Monitor and on the e-Paper display, in this form:

          HH:MM:SS
          YYYY/MM/DD
          Lat DD.DDDDDDD N
          Lon DDD.DDDDDDD E

      The time and date are zero-padded. The latitude and longitude are not. They are in degrees, with 7 decimal
      places, followed by N or S, and E or W. If any of the RMC time, date, latitude or longitude fields are empty
      (e.g. before the GNSS has a fix), "--:--:--", "----/--/--", "Lat No Fix" or "Lon No Fix" is shown instead

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. The display is placed into deep sleep after each update.

  Requires:
    * SparkFun Iridium 9604 Library v1.0.0 or later
      http://librarymanager/All#SparkFun_Iridium_9604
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
#include "driver/gpio.h"                           // gpio_pullup_en()
#include <SparkFun_Iridium_9604.h>                 // Click here to get the library: http://librarymanager/All#SparkFun_Iridium_9604
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
#include <SparkFun_SSD168x_Library.h>              // Click here to get the library: http://librarymanager/All#SparkFun_SSD168x_Library
#include "EPaperText.h"

// ESP32-S3 GPIO connections
const int EXT_CS_1 = 1;    // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2;    // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;       // VP_EN       : High enables the 3.3V_P peripheral power zone (e-Paper display)
const int EP_BUSY = 5;     // e-Paper BUSY
const int EP_RES = 6;      // e-Paper RES# (reset)
const int EP_DC = 7;       // e-Paper D/C# (data / command)
const int I2C_SDA = 8;     // SDA - main I2C bus (TCA9555)
const int I2C_SCL = 9;     // SCL - main I2C bus (TCA9555)
const int SD_CS = 10;      // microSD CS# - shares the SPI bus
const int SPI_PICO = 11;   // SPI PICO (MOSI)
const int SPI_SCLK = 12;   // SPI SCLK
const int SPI_POCI = 13;   // SPI POCI (MISO) - used by the microSD card
const int EP_CS = 15;      // e-Paper CS# (chip select)
const int SERIAL1_TX = 17; // TXD1 - to the RockBLOCK TXDI (via U2)
const int SERIAL1_RX = 18; // RXD1 - from the RockBLOCK RXDO (via U16)
const int RB_CHG_EN = 21;  // RB_~CHG_EN  : RockBLOCK supercapacitor charger enable - active low. High disables the charger

// The 9604 baud rate. The 9604 defaults to 115200 baud
const unsigned long MODULE_BAUD = 115200;

// Wait for the supercapacitors to charge before the first begin attempt
const unsigned long CHARGE_WAIT_MS = 10000;

// After modulePowerOn(), give the 9604 this long to start (as in the library's Satellite_Example5_Sleep)
const unsigned long MODULE_START_MS = 5000;

// If a begin attempt fails, wait this long before the next
const unsigned long BEGIN_RETRY_MS = 1000;

// After this many failed begin attempts, pulse PWR_ON again
const int POWER_ON_RETRY_ATTEMPTS = 10;

// Serial1 receive buffer size. The e-Paper update blocks the loop for a while: a large buffer
// holds the 9604 data until the loop can read it
const size_t SERIAL1_RX_BUFFER_SIZE = 4096;

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_BUZZER = 8;       // P10
const uint8_t EXP_RB_PWR_ON_IN = 9; // P11 - RockBLOCK On/Off input. Driving it high toggles the 9604 power
const uint8_t EXP_RB_RESET = 10;    // P12 - RockBLOCK manual reset FET gate. Driving it high resets the 9604
const uint8_t EXP_RGB_B = 11;       // P13
const uint8_t EXP_RGB_R = 12;       // P14
const uint8_t EXP_RGB_G = 13;       // P15
const uint8_t EXP_RB_ISO = 14;      // P16 - ~OE of the RockBLOCK signal switches. Low connects the 9604 signals
const uint8_t EXP_NUM_PINS = 16;

// The 9604. The Shield does not connect the 9604 power and reset pins to the ESP32-S3 (they are on the TCA9555),
// so the library is not given a power or reset pin (-1). The pin write callbacks are used instead (see below).
// maxInitTries is 0: each begin() is a single, quick attempt at MODULE_BAUD. With the default of 9, a failed begin()
// can take minutes - and, because the library can now drive PWR_ON, it would also try power-cycling the 9604.
// The loop in setup() retries until the 9604 responds
SFE_IRIDIUM_9604 myModule(-1, -1, 0);

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

EPaperText ePaper;

// The most recent RMC fields, copied by rmcCallback()
struct
{
  char time[16];   // hhmmss.ss (UTC)
  char date[8];    // ddmmyy (UTC)
  char status[2];  // A = valid, V = not valid (no fix)
  char lat[16];    // Latitude in degrees (the library converts ddmm.mmmmm to degrees). Empty if no fix
  char NS[2];      // N or S
  char lon[16];    // Longitude in degrees. Empty if no fix
  char EW[2];      // E or W
} rmc;
volatile bool rmcReceived = false;

// Configure a pin as an output and drive it high, without a low glitch
void pinOutputHigh(int pin)
{
  digitalWrite(pin, HIGH); // Set the level before making the pin an output
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
}

// Configure a TCA9555 pin as an output and drive it low, without a high glitch
void expanderOutputLow(uint8_t pin)
{
  io.digitalWrite(pin, LOW); // Set the level before making the pin an output
  io.pinMode(pin, OUTPUT);
  io.digitalWrite(pin, LOW);
}

// Library callback: write the 9604 PWR_ON pin. state is the level the 9604 PWR_ON pin should see:
// false = pull PWR_ON low (asserted); true = release PWR_ON.
// On the Shield, driving RB_PWR_ON_IN high turns on a FET on the RockBLOCK which pulls PWR_ON low.
// So RB_PWR_ON_IN is the inverse of state
void powerOnPinWrite(bool state)
{
  io.digitalWrite(EXP_RB_PWR_ON_IN, state ? LOW : HIGH);
}

// Library callback: write the 9604 RESET pin. state is the level the 9604 RESET_N pin should see:
// false = pull RESET_N low (asserted); true = release RESET_N.
// On the Shield, driving RB_RESET high turns on FET Q5, which pulls the RockBLOCK manual reset (~MR) low.
// So RB_RESET is the inverse of state
void resetPinWrite(bool state)
{
  io.digitalWrite(EXP_RB_RESET, state ? LOW : HIGH);
}

// Callback: rmcCallback is called by bufferedPoll (via checkCallbacks) when a new RMC message has arrived.
// Copy the fields, so they can be printed and displayed in loop()
void rmcCallback(SparkFun_Iridium_9604::nmeaCallbackDataCommon_t *theData)
{
  SparkFun_Iridium_9604::nmeaMessage *msg = myModule.getNmeaMessagePtr(theData);

  strlcpy(rmc.time, myModule.getNmeaMessageFieldCallback(msg, "time").c_str(), sizeof(rmc.time));
  strlcpy(rmc.date, myModule.getNmeaMessageFieldCallback(msg, "date").c_str(), sizeof(rmc.date));
  strlcpy(rmc.status, myModule.getNmeaMessageFieldCallback(msg, "status").c_str(), sizeof(rmc.status));
  strlcpy(rmc.lat, myModule.getNmeaMessageFieldCallback(msg, "lat").c_str(), sizeof(rmc.lat));
  strlcpy(rmc.NS, myModule.getNmeaMessageFieldCallback(msg, "NS").c_str(), sizeof(rmc.NS));
  strlcpy(rmc.lon, myModule.getNmeaMessageFieldCallback(msg, "lon").c_str(), sizeof(rmc.lon));
  strlcpy(rmc.EW, myModule.getNmeaMessageFieldCallback(msg, "EW").c_str(), sizeof(rmc.EW));

  rmcReceived = true;
}

// Print the RMC data to the Serial Monitor and the e-Paper display
void showRMC()
{
  Serial.println();
  Serial.printf("RMC status: %s (%s)\r\n", rmc.status[0] ? rmc.status : "-",
                (rmc.status[0] == 'A') ? "valid fix" : "no fix");

  // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
  // Each line is also echoed to the Serial Monitor

  // Time: hhmmss.ss -> HH:MM:SS
  if (strlen(rmc.time) >= 6)
    ePaper.printf("%.2s:%.2s:%.2s", &rmc.time[0], &rmc.time[2], &rmc.time[4]);
  else
    ePaper.printf("--:--:--");

  // Date: ddmmyy -> YYYY/MM/DD
  if (strlen(rmc.date) == 6)
    ePaper.printf("20%.2s/%.2s/%.2s", &rmc.date[4], &rmc.date[2], &rmc.date[0]);
  else
    ePaper.printf("----/--/--");

  // Latitude and longitude: degrees with 7 decimal places, no zero padding, then N / S or E / W
  if (rmc.lat[0] != 0)
    ePaper.printf("Lat %.7f %s", atof(rmc.lat), rmc.NS);
  else
    ePaper.printf("Lat No Fix");
  if (rmc.lon[0] != 0)
    ePaper.printf("Lon %.7f %s", atof(rmc.lon), rmc.EW);
  else
    ePaper.printf("Lon No Fix");

  // Send the four lines to the display (partial update), then deep sleep
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}

void setup()
{
  // Disable the RockBLOCK supercapacitor charger (RB_~CHG_EN high) until the RockBLOCK signals are configured
  pinOutputHigh(RB_CHG_EN);

  // Start Serial1 on the RockBLOCK pins now, so TXD1 (RB_TXDI) idles high from the start - not low (undriven)
  // while the example waits for the supercapacitors to charge. (On the ESP32-S3, Serial1 defaults to other pins.)
  // setRxBufferSize must be called before begin
  Serial1.setRxBufferSize(SERIAL1_RX_BUFFER_SIZE);
  Serial1.begin(MODULE_BAUD, SERIAL_8N1, SERIAL1_RX, SERIAL1_TX); // baud, config, RX pin, TX pin
  // The bus switch only passes a high level of about 2.3 - 2.5V: the internal pull-up takes RXD1 to a full 3.3V
  gpio_pullup_en((gpio_num_t)SERIAL1_RX);

  // Deselect all of the devices on the shared SPI bus
  pinOutputHigh(EXT_CS_1);
  pinOutputHigh(EXT_CS_2);
  pinOutputHigh(SD_CS);
  pinOutputHigh(EP_CS);

  // Enable peripheral power - for the e-Paper display
  pinOutputHigh(VP_EN);

  delay(1000); // Let the power stabilize, and give the native USB serial port time to enumerate

  Serial.begin(115200);
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example20_9604_NMEA_RMC");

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

  // TCA9555: all pins inputs, except RGB_R, RGB_G, RGB_B, BUZZER, RB_PWR_ON_IN, RB_RESET and RB_ISO
  Wire.begin(I2C_SDA, I2C_SCL);
  if (io.begin(TCA9555_ADDRESS, Wire) == false)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  for (uint8_t pin = 0; pin < EXP_NUM_PINS; pin++)
  {
    if ((pin != EXP_BUZZER) && (pin != EXP_RGB_R) && (pin != EXP_RGB_G) && (pin != EXP_RGB_B) &&
        (pin != EXP_RB_PWR_ON_IN) && (pin != EXP_RB_RESET) && (pin != EXP_RB_ISO))
      io.pinMode(pin, INPUT);
  }
  // RGB LED and buzzer off
  expanderOutputLow(EXP_RGB_R);
  expanderOutputLow(EXP_RGB_G);
  expanderOutputLow(EXP_RGB_B);
  expanderOutputLow(EXP_BUZZER);
  // RB_PWR_ON_IN and RB_RESET low: do not toggle the 9604 power, do not reset the 9604
  expanderOutputLow(EXP_RB_PWR_ON_IN);
  expanderOutputLow(EXP_RB_RESET);
  // RB_ISO low: connect the RockBLOCK 9604 signals to the ESP32-S3
  expanderOutputLow(EXP_RB_ISO);
  Serial.println("TCA9555 configured. RockBLOCK signals connected");

  // Enable the RockBLOCK supercapacitor charger (RB_~CHG_EN low)
  digitalWrite(RB_CHG_EN, LOW);
  Serial.println("RockBLOCK supercapacitor charger enabled");

  // Pass the PWR_ON and RESET pin write callbacks to the library
  myModule.setPowerOnPinWriteCallback(&powerOnPinWrite);
  myModule.setResetPinWriteCallback(&resetPinWrite);

  // Give the supercapacitors time to charge. (ePaper.printf also prints the line on the Serial Monitor)
  ePaper.printf("Waiting 10 secs");
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
  delay(CHARGE_WAIT_MS);

  // Turn the 9604 on: pulse PWR_ON (through powerOnPinWrite), as in the library's Satellite_Example5_Sleep.
  // The 9604 does not always turn itself on - e.g. after AT+CPWROFF it stays off until PWR_ON is pulsed
  ePaper.printf("Power on 9604");
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
  myModule.modulePowerOn();
  delay(MODULE_START_MS); // Give the 9604 time to start

  ePaper.printf("Begin 9604 comms");
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();

  // Try to begin communication with the 9604 until it responds.
  // If the supercapacitors were not charged when PWR_ON was pulsed, the 9604 may still be off: pulse it again every
  // POWER_ON_RETRY_ATTEMPTS failed attempts
  //myModule.enableDebugging(); // Uncomment this line to enable helpful debug messages on Serial
  int attempt = 0;
  while (true)
  {
    attempt++;
    Serial.printf("Begin attempt %d: ", attempt);
    if (myModule.begin(Serial1, MODULE_BAUD))
      break;
    Serial.println("no response from the 9604. Retrying...");
    if ((attempt % POWER_ON_RETRY_ATTEMPTS) == 0)
    {
      Serial.println("Pulsing PWR_ON again to turn the 9604 on...");
      myModule.modulePowerOn();
      delay(MODULE_START_MS);
    }
    else
      delay(BEGIN_RETRY_MS);
  }
  Serial.println("Iridium 9604 connected!");

  // Turn the GNSS on. The NMEA messages are sent to the UART which started the GNSS (with AT+UGPS)
  // On the Iridium 9604, the GNSS may already be on: the satellite stack uses it to find its location.
  // gpsPower does nothing if the GNSS is already on.
  if (myModule.gpsPower(true) != IRIDIUM_9604_SUCCESS)
    Serial.println("gpsPower failed! Continuing anyway...");

  // Enable the NMEA RMC message as a URC: one message per navigation solution (rate 1)
  if (myModule.setNMEAoutput("RMC", 1, IRIDIUM_9604_NMEA_OUTPUT_URC) != IRIDIUM_9604_SUCCESS)
    Serial.println("setNMEAoutput failed!");

  // Set up a callback for NMEA RMC messages. Call rmcCallback() each time one arrives.
  // Note: this does not enable the RMC message (setNMEAoutput does that). All this does is register the callback.
  myModule.setNmeaCallbackPtr("RMC", &rmcCallback);

  Serial.println("Waiting for NMEA RMC messages...");
}

void loop()
{
  myModule.bufferedPoll(); // Process the +UUGNMEA URCs. bufferedPoll calls checkCallbacks to call the callback(s)

  if (rmcReceived)
  {
    rmcReceived = false;
    showRMC();
  }

  delay(50);
}
