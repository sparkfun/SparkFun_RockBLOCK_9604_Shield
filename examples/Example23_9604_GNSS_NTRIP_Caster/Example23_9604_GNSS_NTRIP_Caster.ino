/*
  SparkFun RockBLOCK 9604 Shield - Example23_9604_GNSS_NTRIP_Caster

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, December 2026.

  This example uses the RockBLOCK 9604 LTE-M (Cat M1) data connection to:
    * Request RTK RTCM correction data from an NTRIP Caster
    * Push the RTCM data to an RTK-capable u-blox GNSS module (e.g. a ZED-F9P or ZED-X20P breakout)
      connected to one of the Shield's Qwiic connectors (J7 or J11)

  The Shield must be mounted on the RockBLOCK 9604, and the RockBLOCK must have a SIM card with a data plan.

  It is Example15_GNSS_NTRIP_Caster_With_Callbacks from the SparkFun Iridium 9604 Library, adapted for the Shield:
    * The 9604 is connected and turned on as in Example20_9604_NMEA_RMC: the RockBLOCK signals are connected
      (RB_ISO), the supercapacitor charger is enabled, the library is given PWR_ON / RESET callbacks (via the
      TCA9555), the example waits 10 seconds, pulses PWR_ON, and retries begin() until the 9604 responds
    * The ESP32-S3 talks to the 9604 on Serial1: TXD1 (GPIO17) to the 9604 TXDI, RXD1 (GPIO18) from the 9604 RXDO
    * The LTE Cat M1 RAT is selected (setRAT does nothing if it is already selected)
    * The 9604 has only just been turned on, so the example waits (up to 3 minutes) for it to register on the
      network, instead of stopping straight away as the library example does
    * The PDP context used by the 9604 internal TCP/IP stack (AT+UDCONF=19, normally cid 1) is checked, and
      activated if needed
    * The u-blox GNSS shares the main I2C bus (SDA GPIO8, SCL GPIO9) with the TCA9555. The Qwiic connectors are
      powered by the 3.3V_P peripheral rail, and their I2C signals pass through a PCA9306 level shifter (U15).
      Both are enabled by VP_EN - which is also needed for the e-Paper display. (See Example08_QwiicGNSS)
    * The RTCM data arrives as +UUSORD URCs. bufferedPoll() reads it and calls processSocketData(), which pushes it
      to the GNSS. The GNSS sends a GGA NMEA message every 10 seconds; pushGPGGA() sends it to the caster
    * If the caster does not send any RTCM data for 20 seconds, the connection is closed. Press any key on the
      Serial Monitor to close the connection, and again to reopen it

  Each time a NAV-PVT message arrives, the latitude, longitude, height, fix type, RTK carrier solution and
  horizontal accuracy estimate are printed on the Serial Monitor, and on the e-Paper display in this form:

      Lat sDD.DDDDDDD
      Lon sDDD.DDDDDDD
      hMSL sMMMM.MMM
      3D Fixed 14mm

  where 's' is the sign: ' ' or '-'. The height is the height above mean sea level (hMSL), in metres.
  The last line is: the fix type (None, DR, 2D, 3D, G+DR or Time); the RTK carrier solution (Float or Fixed -
  left out when there is no RTK solution); and the horizontal accuracy estimate: "999mm", "99.9m" or ">99m".

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. The display is cleared with a full update first.
  All later updates are partial updates. The display is placed into deep sleep after each update.
  The display update blocks the loop for a while, so the Serial1 receive buffer is increased to 4096 bytes:
  it holds the RTCM data until bufferedPoll() can read it.

  Update secrets.h with your NTRIP Caster host, port, mount point, user name and password.
  The user name and password are never printed.

  **************************************************************************************************
  * Important Note:                                                                                *
  *                                                                                                *
  * This example pulls kBytes of correction data from the NTRIP Caster.                            *
  * Depending on your location and service provider, the data rate may exceed the allowable        *
  * rates for LTE-M. Worst case, your service provider may throttle or block the connection.       *
  **************************************************************************************************

  Why an external GNSS? The u-blox M10 GNSS built-in to the Iridium 9604 cannot use RTK corrections: its firmware
  does not support RTCM.

  Requires:
    * SparkFun Iridium 9604 Library v1.0.0 or later
      http://librarymanager/All#SparkFun_Iridium_9604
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
#include "driver/gpio.h"                           // gpio_pullup_en()
#include "base64.h"                                // The ESP32 core's built-in base64 library
#include <SparkFun_u-blox_GNSS_v4.h>               // Click here to get the library: http://librarymanager/All#SparkFun_u-blox_GNSS_v4
#include <SparkFun_Iridium_9604.h>                 // Click here to get the library: http://librarymanager/All#SparkFun_Iridium_9604
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
#include <SparkFun_SSD168x_Library.h>              // Click here to get the library: http://librarymanager/All#SparkFun_SSD168x_Library
#include "EPaperText.h"

#include "secrets.h" // Update secrets.h with your NTRIP Caster details

// ESP32-S3 GPIO connections
const int EXT_CS_1 = 1;    // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2;    // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;       // VP_EN       : High enables 3.3V_P (e-Paper display, Qwiic) and the Qwiic I2C level shifter
const int EP_BUSY = 5;     // e-Paper BUSY
const int EP_RES = 6;      // e-Paper RES# (reset)
const int EP_DC = 7;       // e-Paper D/C# (data / command)
const int I2C_SDA = 8;     // SDA - main I2C bus (TCA9555 and Qwiic)
const int I2C_SCL = 9;     // SCL - main I2C bus (TCA9555 and Qwiic)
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

// Wait this long for the 9604 to register on the network
const unsigned long REGISTRATION_TIMEOUT_MS = 180000;

// If we fail to get any RTCM data for 20s, then disconnect from the caster
const unsigned long maxTimeBeforeHangup_ms = 20000UL;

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

SFE_UBLOX_GNSS myGNSS; // The external u-blox GNSS module - connected via Qwiic (I2C)

volatile int socketNum = -1;          // The TCP socket number. -1 indicates invalid/closed socket
volatile bool connectionOpen = false; // Flag to indicate if the connection to the NTRIP Caster is open
volatile unsigned long lastReceivedRTCM_ms; // Record when data last arrived - so we can time out if required

// The most recent NAV-PVT fields, copied by printPVTdata()
struct
{
  int32_t lat;      // Latitude: degrees * 1e-7
  int32_t lon;      // Longitude: degrees * 1e-7
  int32_t hMSL;     // Height above mean sea level: mm
  uint8_t fixType;  // Fix type
  uint8_t carrSoln; // Carrier solution
  uint32_t hAcc;    // Horizontal accuracy estimate: mm
} pvt;

volatile bool pvtReceived = false;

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

// Stop here forever
void freeze(const char *message)
{
  Serial.println(message);
  while (1)
    delay(1000);
}

// Print one line on the e-Paper display (and the Serial Monitor)
void showLine(const char *line)
{
  ePaper.printf("%s", line);
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}

// Split a latitude or longitude (degrees * 1e-7) into its sign, whole degrees and decimals.
// Integer printing shows all 7 decimal places exactly, with no floating point rounding
void splitDegrees(int32_t degreesE7, char *sign, unsigned long *whole, unsigned long *decimals)
{
  *sign = (degreesE7 < 0) ? '-' : ' ';
  uint32_t magnitude = (degreesE7 < 0) ? (uint32_t)(-(int64_t)degreesE7) : (uint32_t)degreesE7;
  *whole = magnitude / 10000000UL;
  *decimals = magnitude % 10000000UL;
}

// The names of the fix types and carrier solutions
const char *fixName(uint8_t fixType)
{
  static const char *fixNames[] = {"None", "DR", "2D", "3D", "GNSS+DR", "Time"};
  return (fixType <= 5) ? fixNames[fixType] : "?";
}
// The short names of the fix types - for the e-Paper display
const char *fixNameShort(uint8_t fixType)
{
  static const char *fixNames[] = {"None", "DR", "2D", "3D", "G+DR", "Time"};
  return (fixType <= 5) ? fixNames[fixType] : "?";
}

// Format the horizontal accuracy estimate (mm) in at most 5 characters: "999mm", "99.9m" or ">99m"
void formatAccuracy(uint32_t hAcc, char *buf, size_t len)
{
  if (hAcc < 1000)
    snprintf(buf, len, "%lumm", (unsigned long)hAcc);
  else if (hAcc < 99950)
  {
    unsigned long decimetres = (hAcc + 50) / 100; // Round to the nearest 0.1m
    snprintf(buf, len, "%lu.%lum", decimetres / 10, decimetres % 10);
  }
  else
    snprintf(buf, len, ">99m");
}

const char *carrName(uint8_t carrSoln)
{
  static const char *carrNames[] = {"None", "Floating", "Fixed"};
  return (carrSoln <= 2) ? carrNames[carrSoln] : "UNKNOWN";
}

// Print the most recent NAV-PVT data to the Serial Monitor and the e-Paper display
void showPVT()
{
  char latSign, lonSign;
  unsigned long latWhole, latDecimals, lonWhole, lonDecimals;
  splitDegrees(pvt.lat, &latSign, &latWhole, &latDecimals);
  splitDegrees(pvt.lon, &lonSign, &lonWhole, &lonDecimals);
  char hSign = (pvt.hMSL < 0) ? '-' : ' ';
  uint32_t hMagnitude = (pvt.hMSL < 0) ? (uint32_t)(-(int64_t)pvt.hMSL) : (uint32_t)pvt.hMSL;

  Serial.printf("Lat: %c%lu.%07lu  Long: %c%lu.%07lu  Height: %c%lu.%03lu  Fix: %d (%s)  Carrier Solution: %d (%s)  Horizontal Accuracy Estimate: %lu (mm)\r\n",
                latSign, latWhole, latDecimals, lonSign, lonWhole, lonDecimals,
                hSign, (unsigned long)(hMagnitude / 1000), (unsigned long)(hMagnitude % 1000),
                pvt.fixType, fixName(pvt.fixType), pvt.carrSoln, carrName(pvt.carrSoln), (unsigned long)pvt.hAcc);

  // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
  // Each line is also echoed to the Serial Monitor
  ePaper.printf("Lat %c%lu.%07lu", latSign, latWhole, latDecimals);
  ePaper.printf("Lon %c%lu.%07lu", lonSign, lonWhole, lonDecimals);
  ePaper.printf("hMSL %c%lu.%03lu", hSign, (unsigned long)(hMagnitude / 1000), (unsigned long)(hMagnitude % 1000));
  char accuracy[8];
  formatAccuracy(pvt.hAcc, accuracy, sizeof(accuracy));
  if ((pvt.carrSoln == 1) || (pvt.carrSoln == 2)) // RTK Float or Fixed
    ePaper.printf("%s %s %s", fixNameShort(pvt.fixType), (pvt.carrSoln == 1) ? "Float" : "Fixed", accuracy);
  else
    ePaper.printf("%s %s", fixNameShort(pvt.fixType), accuracy);

  // Send the four lines to the display (partial update), then deep sleep
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}

// Callback: pushGPGGA is called (by checkCallbacks) when new GPGGA NMEA data arrives.
// Push the GGA to the caster - with CR LF
void pushGPGGA(nmeaCallbackDataCommon_t *theData)
{
  if (connectionOpen)
  {
    nmeaMessage *msg = myGNSS.getNmeaMessagePtr(theData);

    // The callback copy holds the complete NMEA sentence. Make sure it ends with \r\n
    const char *sentence = (const char *)(msg->_callbackStorage + ((uint32_t)msg->_callbackReadIndex * msg->_messageLength));
    String gga = String(sentence);
    gga.trim();
    gga += "\r\n";

    Serial.print("Pushing GGA to server: ");
    Serial.print(gga);

    myModule.socketWrite(socketNum, gga); // Push our current GGA sentence to the caster
  }
}

// Callback: printPVTdata is called (by checkCallbacks) when new NAV-PVT data arrives.
// The fields are extracted by name. See the GNSS v4 ubxMessages/ubxNAVPVT.h for the field names.
// Copy the fields, so they can be printed and displayed in loop()
void printPVTdata(ubxCallbackDataCommon_t *theData)
{
  ubxMessage *msg = myGNSS.getUbxMessagePtr(theData);
  pvt.lat = (int32_t)myGNSS.getUbxMessageFieldCallback(msg, "lat");
  pvt.lon = (int32_t)myGNSS.getUbxMessageFieldCallback(msg, "lon");
  pvt.hMSL = (int32_t)myGNSS.getUbxMessageFieldCallback(msg, "hMSL");
  pvt.fixType = (uint8_t)myGNSS.getUbxMessageFieldCallback(msg, "fixType");
  pvt.carrSoln = (uint8_t)myGNSS.getUbxMessageFieldCallback(msg, "carrSoln");
  pvt.hAcc = (uint32_t)myGNSS.getUbxMessageFieldCallback(msg, "hAcc");
  pvtReceived = true;
}

// Callback: processSocketData is called by bufferedPoll when RTCM data arrives from the caster.
// Push it to the GNSS
void processSocketData(int socket, const char *theData, int dataLength, IPAddress remoteAddress, int remotePort)
{
  Serial.printf("processSocketData: Data received on socket %d. Length is %d", socket, dataLength);
  if (connectionOpen)
  {
    Serial.println(". Pushing it to the GNSS...");
    myGNSS.pushRawData((uint8_t *)theData, (size_t)dataLength);
    lastReceivedRTCM_ms = millis(); // Update lastReceivedRTCM_ms
  }
  else
    Serial.println();
}

// Callback: processSocketClose is called by bufferedPoll when the socket is closed by the remote (+UUSOCL)
void processSocketClose(int socket)
{
  Serial.printf("processSocketClose: Socket %d closed!\r\n", socket);
  if (socket == socketNum)
  {
    socketNum = -1;
    connectionOpen = false;
  }
}

void closeConnection(volatile int *theSocket, volatile bool *connectionIsOpen)
{
  // Check the socket is actually open, otherwise we'll get an error when we try to close it
  if (*theSocket >= 0)
  {
    myModule.socketClose(*theSocket);
    Serial.println("closeConnection: Connection closed!");
  }
  else
    Serial.println("closeConnection: Connection was already closed!");

  *theSocket = -1;           // Clear the socket number to indicate it is closed
  *connectionIsOpen = false; // Flag that the connection is closed
}

// Connect to the NTRIP Caster. Return true if the connection is successful
bool beginClient(volatile int *theSocket, volatile bool *connectionIsOpen)
{
  // Sanity check - return now if the socket is already open (should be impossible, but still...)
  if (*theSocket >= 0)
  {
    Serial.printf("beginClient: Socket is already open%s\r\n", *connectionIsOpen ? " and the connection is open!" : "!");
    return (false);
  }

  Serial.println("beginClient: Opening TCP socket");
  *theSocket = myModule.socketOpen(IRIDIUM_9604_TCP);
  if (*theSocket == -1)
  {
    Serial.println("beginClient: socketOpen failed!");
    return (false);
  }
  Serial.printf("beginClient: Using socket %d\r\n", *theSocket);

  Serial.printf("beginClient: Connecting to %s on port %u\r\n", casterHost, (unsigned)casterPort);
  if (myModule.socketConnect(*theSocket, casterHost, casterPort) != IRIDIUM_9604_SUCCESS)
  {
    Serial.println("beginClient: socketConnect failed!");
    closeConnection(theSocket, connectionIsOpen);
    return (false);
  }
  Serial.printf("beginClient: Connected to %s : %u\r\n", casterHost, (unsigned)casterPort);
  Serial.printf("beginClient: Requesting NTRIP Data from mount point %s\r\n", mountPoint);

  // Set up the server request (GET)
  const int SERVER_BUFFER_SIZE = 512;
  char *serverRequest = new char[SERVER_BUFFER_SIZE];
  memset(serverRequest, 0, SERVER_BUFFER_SIZE);
  snprintf(serverRequest, SERVER_BUFFER_SIZE, "GET /%s HTTP/1.0\r\nUser-Agent: NTRIP SparkFun u-blox Client v1.0\r\n", mountPoint);

  // Set up the credentials
  const int CREDENTIALS_BUFFER_SIZE = 512;
  char *credentials = new char[CREDENTIALS_BUFFER_SIZE];
  memset(credentials, 0, CREDENTIALS_BUFFER_SIZE);
  if (strlen(casterUser) == 0)
  {
    strncpy(credentials, "Accept: */*\r\nConnection: close\r\n", CREDENTIALS_BUFFER_SIZE - 1);
  }
  else
  {
    // Pass base64 encoded user:pw
    char userCredentials[sizeof(casterUser) + sizeof(casterUserPW) + 1]; // The ':' takes up a spot
    snprintf(userCredentials, sizeof(userCredentials), "%s:%s", casterUser, casterUserPW);
    Serial.println("beginClient: Sending credentials (not printed)");
    base64 b; // Encode with the ESP32 built-in library
    String encodedCredentials = b.encode(userCredentials);
    snprintf(credentials, CREDENTIALS_BUFFER_SIZE, "Authorization: Basic %s\r\n", encodedCredentials.c_str());
  }

  // Add the encoded credentials to the server request
  strncat(serverRequest, credentials, SERVER_BUFFER_SIZE - strlen(serverRequest) - 1);
  strncat(serverRequest, "\r\n", SERVER_BUFFER_SIZE - strlen(serverRequest) - 1);
  Serial.printf("beginClient: serverRequest size: %u of %d bytes available\r\n", (unsigned)strlen(serverRequest), SERVER_BUFFER_SIZE);

  // Send the server request. (It is not printed: it contains the credentials, base64 encoded - which is not encryption)
  Serial.printf("beginClient: Sending server request for mount point %s\r\n", mountPoint);
  myModule.socketWrite(*theSocket, (const char *)serverRequest);
  memset(serverRequest, 0, SERVER_BUFFER_SIZE); // Do not leave the credentials in memory
  memset(credentials, 0, CREDENTIALS_BUFFER_SIZE);
  delete[] serverRequest;
  delete[] credentials;

  // Wait up to 5 seconds for response. Poll the number of available bytes. Don't use the callback yet
  unsigned long startTime = millis();
  int availableLength = 0;
  while (availableLength == 0)
  {
    myModule.socketReadAvailable(*theSocket, &availableLength);
    if (millis() - startTime > 5000)
    {
      Serial.println("beginClient: Caster timed out!");
      closeConnection(theSocket, connectionIsOpen);
      return (false);
    }
    delay(100);
  }
  Serial.printf("beginClient: server replied with %d bytes\r\n", availableLength);

  // Check the reply
  int connectionResult = 0;
  const size_t RESPONSE_SIZE = 512 * 4;
  char *response = new char[RESPONSE_SIZE];
  memset(response, 0, RESPONSE_SIZE);
  size_t responseSpot = 0;
  while ((availableLength > 0) && (connectionResult == 0)) // Read bytes from the caster and store them
  {
    if ((responseSpot + availableLength) >= (RESPONSE_SIZE - 1)) // Exit the loop if we get too much data
      break;

    myModule.socketRead(*theSocket, availableLength, &response[responseSpot]);
    responseSpot += availableLength;

    if (strstr(response, "200") != NULL) // Look for '200 OK'
    {
      Serial.println("beginClient: 200 seen!");
      connectionResult = 200;
    }
    if (strstr(response, "401") != NULL) // Look for '401 Unauthorized'
    {
      Serial.println("beginClient: Hey - your credentials look bad! Check your caster username and password.");
      connectionResult = 401;
    }

    myModule.socketReadAvailable(*theSocket, &availableLength); // Update availableLength
    Serial.printf("beginClient: socket now has %d bytes available\r\n", availableLength);
  }
  delete[] response;

  if (connectionResult != 200)
  {
    Serial.printf("beginClient: Failed to connect to %s\r\n", casterHost);
    closeConnection(theSocket, connectionIsOpen);
    return (false);
  }

  Serial.printf("beginClient: Connected to: %s\r\n", casterHost);
  lastReceivedRTCM_ms = millis(); // Reset timeout
  *connectionIsOpen = true;
  return (true);
}

// Check the connection.
// Return false if: the connection has dropped, or if we receive no data for maxTimeBeforeHangup_ms
bool checkConnection(int theSocket, bool connectionIsOpen)
{
  if ((theSocket < 0) || !connectionIsOpen) // Check that the connection is still open
  {
    Serial.println("checkConnection: Connection dropped!");
    return (false); // Connection has dropped - return false
  }

  // Timeout if we don't have new data for maxTimeBeforeHangup_ms
  if ((millis() - lastReceivedRTCM_ms) > maxTimeBeforeHangup_ms)
  {
    Serial.println("checkConnection: RTCM timeout!");
    return (false); // Connection has timed out - return false
  }

  return (true);
}

// Has the user pressed a key?
bool keyPressed()
{
  if (Serial.available()) // Check for a new key press
  {
    delay(100);                // Wait for any more keystrokes to arrive
    while (Serial.available()) // Empty the serial buffer
      Serial.read();
    return (true);
  }
  return (false);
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

  // Enable peripheral power - for the e-Paper display and the Qwiic GNSS. This also enables the Qwiic I2C level shifter
  pinOutputHigh(VP_EN);

  delay(1000); // Let the power stabilize, and give the native USB serial port time to enumerate

  Serial.begin(115200);
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example23_9604_GNSS_NTRIP_Caster");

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

  // This example needs LTE Cat M1. setRAT does nothing if LTE Cat M1 is already selected.
  // (If the RAT does need to be changed, setRAT reboots the module - which takes a few seconds.)
  if (myModule.setRAT(IRIDIUM_9604_RAT_LTE_CAT_M1) != IRIDIUM_9604_SUCCESS)
    freeze("Unable to select the LTE Cat M1 radio access technology! Freezing...");

  // Wait for the 9604 to register on the network. It has only just been turned on, so this can take a while
  showLine("Waiting for LTE");
  String currentOperator = "";
  unsigned long registrationStart = millis();
  while (myModule.getOperator(&currentOperator) != IRIDIUM_9604_SUCCESS)
  {
    if (millis() - registrationStart > REGISTRATION_TIMEOUT_MS)
      freeze("The Iridium 9604 did not connect to an operator. Check the SIM card and the LTE antenna. Freezing...");
    Serial.println("Not yet connected to an operator. Waiting...");
    delay(5000);
  }
  Serial.print("Connected to: ");
  Serial.println(currentOperator);
  ePaper.printf("%.18s", currentOperator.c_str());
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();

  // The Iridium 9604 does not support the SARA-R5's AT+UPSD / AT+UPSDA data profiles. Its internal TCP/IP stack uses
  // the PDP (Packet Data Protocol) context set by AT+UDCONF=19 (cid 1 - the default EPS bearer), which the network
  // activates during the LTE attach. Check that PDP context is active - and activate it if it is not
  int pdpCid = 1;
  if (myModule.getDefaultPDPcontext(&pdpCid) != IRIDIUM_9604_SUCCESS)
    Serial.println("Warning: getDefaultPDPcontext failed. Assuming PDP context 1");
  bool pdpActive = false;
  if ((myModule.getPDPcontextState(pdpCid, &pdpActive) != IRIDIUM_9604_SUCCESS) || !pdpActive)
  {
    Serial.print("Activating PDP context ");
    Serial.println(pdpCid);
    if (myModule.activatePDPcontext(true, pdpCid) != IRIDIUM_9604_SUCCESS)
      freeze("activatePDPcontext failed! Freezing...");
  }

  // Set a callback to process the socket data. This will push the RTCM data to the GNSS
  myModule.setSocketReadCallbackPlus(&processSocketData);

  // Set a callback to process the socket close
  myModule.setSocketCloseCallback(&processSocketClose);

  // Connect to the u-blox GNSS on the Qwiic bus (default I2C address 0x42). Wire has already been started on
  // GPIO8 / GPIO9 - for the TCA9555
  showLine("Begin GNSS");
  // myGNSS.enableDebugging(); // Uncomment this line to enable helpful GNSS debug messages on the Serial Monitor
  while (myGNSS.begin(Wire) == false)
  {
    Serial.println("u-blox GNSS not detected at default I2C address. Please check the Qwiic connection. Retrying...");
    delay(1000);
  }
  Serial.println("u-blox GNSS connected");

  myGNSS.setI2COutput(COM_TYPE_UBX | COM_TYPE_NMEA);                // Set the I2C port to output both NMEA and UBX messages
  myGNSS.setI2CInput(COM_TYPE_UBX | COM_TYPE_NMEA | COM_TYPE_RTCM3); // Be sure RTCM3 input is enabled. UBX + RTCM3 is not a valid state.

  myGNSS.setDGNSSConfiguration(SFE_UBLOX_DGNSS_MODE_FIXED); // Set the differential mode - ambiguities are fixed whenever possible

  myGNSS.setNavigationFrequency(1); // Set the navigation rate to 1Hz

  myGNSS.setMainTalkerID(SFE_UBLOX_MAIN_TALKER_ID_GP); // Change the NMEA talker ID to GP

  myGNSS.setNmeaCallbackPtr("GGA", &pushGPGGA); // Set up the callback for GPGGA

  myGNSS.setVal8(UBLOX_CFG_MSGOUT_NMEA_ID_GGA_I2C, 10); // Tell the module to output GGA every 10 seconds

  myGNSS.setAutoUBX("NAV", "PVT", true);                  // Enable automatic NAV PVT messages
  myGNSS.setAutoCallbackPtr("NAV", "PVT", &printPVTdata); // Call printPVTdata when NAV PVT arrives

  showLine("Connecting NTRIP");
}

// Use a 'state machine' to open and close the connection
enum states
{
  open_connection,
  check_connection_and_wait_for_keypress,
  close_connection,
  waiting_for_keypress
};
states state = open_connection;

void loop()
{
  myGNSS.checkUblox();     // Check for the arrival of new GNSS data and process it.
  myGNSS.checkCallbacks(); // Check if any GNSS callbacks are waiting to be processed.

  myModule.bufferedPoll(); // Process the Iridium 9604 URC's. This pushes the incoming RTCM data to the GNSS.

  if (pvtReceived) // Print and display the NAV-PVT data
  {
    pvtReceived = false;
    showPVT();
  }

  switch (state)
  {
  case open_connection:
    Serial.println("Connecting to the NTRIP caster...");
    if (beginClient(&socketNum, &connectionOpen)) // Try to open the connection to the caster
    {
      Serial.println("Connected to the NTRIP caster! Press any key to disconnect...");
      state = check_connection_and_wait_for_keypress; // Move on
    }
    else
    {
      Serial.println("Could not connect to the caster. Trying again in 5 seconds.");
      for (int i = 0; i < 50; i++) // Keep the GNSS data flowing while we wait
      {
        myGNSS.checkUblox();
        myGNSS.checkCallbacks();
        myModule.bufferedPoll();
        delay(100);
      }
    }
    break;

  case check_connection_and_wait_for_keypress:
    // If the connection has dropped or timed out, or if the user has pressed a key
    if ((checkConnection(socketNum, connectionOpen) == false) || (keyPressed()))
      state = close_connection; // Move on
    break;

  case close_connection:
    Serial.println("Closing the connection to the NTRIP caster...");
    closeConnection(&socketNum, &connectionOpen);
    Serial.println("Press any key to reconnect...");
    state = waiting_for_keypress; // Move on
    break;

  case waiting_for_keypress:
    // If the user has pressed a key
    if (keyPressed())
      state = open_connection; // Move on
    break;
  }

  delay(1);
}
