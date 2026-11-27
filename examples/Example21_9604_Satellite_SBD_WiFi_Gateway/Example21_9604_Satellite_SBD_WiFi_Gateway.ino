/*
  SparkFun RockBLOCK 9604 Shield - Example21_9604_Satellite_SBD_WiFi_Gateway

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example is a comprehensive test of the Shield's capabilities, including ESP32-S3 WiFi and 9604 SBD
  satellite communication. The Shield must be mounted on the RockBLOCK 9604.

  The ESP32-S3 creates a WiFi Access Point. Connect a phone, tablet or computer to it: a captive portal web page
  opens, where you can send and receive Iridium Short Burst Data (SBD) messages through the 9604.
  Sending and receiving messages uses Iridium credits!

  This example:
    * Starts the 9604 exactly as Example20_9604_NMEA_RMC does: RB_~CHG_EN, the early UART, the TCA9555, the
      PWR_ON / RESET callbacks, the 10 second charging wait, modulePowerOn(), then begin() until the 9604 responds
    * Selects the satellite RAT, enables the NMEA RMC message and registers an RMC callback (the RMC data is sent
      to the web page - not printed)
    * Reads the 9604 satellite serial number and IMEI (getSatelliteSerialNumber). It keeps retrying until they have
      been read: the Access Point is never started with a default SSID or password
    * Reads the WiFi password from NVS. On first use (or if the Nav Switch CENTER button is held down at start-up)
      it generates a new random password: SHA-256(32 random bytes + IMEI) as 16 characters (80 bits). The random
      bytes come from the ESP32-S3 hardware random number generator. The password is never printed to the console
    * Starts the WiFi Access Point: SSID "RB9604_" + the serial number, WPA2 / WPA3, up to 4 stations
    * Shows the SSID and password on the e-Paper display, then puts the display into deep sleep
    * Runs a DNS server (every name points to the Shield) and a web server, so the web page opens as a captive portal
    * Talks to the web page over a WebSocket: the RMC data, the SBD status and the received messages go to every
      page. The first page to connect has the 'write' privileges (and a session token); all other pages are read
      only. When the 'write' page closes, the read only pages reconnect and the first one gets the 'write'
      privileges. The ESP32-S3 checks every command: the page's token, the message length and characters
    * Runs the SBD sessions in the background (setSBDCallback), so the web page keeps updating during a session
    * Sends a message made only of pairs of HEX digits (0-9, A-F) as binary (sendReceiveSBDBinary), any other
      message as text. Turns the NMEA messages off during each SBD session, and back on when it is complete.
      Prints the result of every SBD session on the console

  The web page (HTML, CSS and JavaScript) is in web_pages/Example21_9604_Satellite_SBD_WiFi_Gateway. web_assets.h is generated
  from it by generate_web_assets_h.py. SbdPortal.h holds the code which is the same for Arduino and ESP-IDF.

  Requires:
    * SparkFun Iridium 9604 Library v1.0.0 or later
      http://librarymanager/All#SparkFun_Iridium_9604
    * SparkFun SSD168x Library v1.0.0 or later
      http://librarymanager/All#SparkFun_SSD168x_Library
    * SparkFun I2C Expander Arduino Library v1.0.3 or later (adds 16-bit PCA9555/TCA9555 support)
      http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
    * ESPAsyncWebServer and AsyncTCP by ESP32Async (WebSockets; serves several pages at once)
      https://github.com/ESP32Async/ESPAsyncWebServer
      https://github.com/ESP32Async/AsyncTCP

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port)
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)
    * Partition Scheme: "16M Flash (3MB APP/9.9MB FATFS)" - the example is too large for the default partition

  Open the Serial Monitor at 115200 baud to see the output.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <SPI.h>
#include <Wire.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <AsyncTCP.h>                              // https://github.com/ESP32Async/AsyncTCP
#include <ESPAsyncWebServer.h>                     // https://github.com/ESP32Async/ESPAsyncWebServer
#include "esp_wifi.h"
#include "driver/gpio.h"                           // gpio_pullup_en()
#include <SparkFun_Iridium_9604.h>                 // Click here to get the library: http://librarymanager/All#SparkFun_Iridium_9604
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
#include <SparkFun_SSD168x_Library.h>              // Click here to get the library: http://librarymanager/All#SparkFun_SSD168x_Library
#include "EPaperText.h"
#include "SbdPortal.h"
#include "web_assets.h"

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

// The 9604 (as Example20_9604_NMEA_RMC)
const unsigned long MODULE_BAUD = 115200;     // The 9604 defaults to 115200 baud
const unsigned long CHARGE_WAIT_MS = 10000;   // Wait for the supercapacitors to charge before the first begin attempt
const unsigned long MODULE_START_MS = 5000;   // After modulePowerOn(), give the 9604 this long to start
const unsigned long BEGIN_RETRY_MS = 1000;    // If a begin attempt fails, wait this long before the next
const int POWER_ON_RETRY_ATTEMPTS = 10;       // After this many failed begin attempts, pulse PWR_ON again
const unsigned long SERIAL_NUMBER_RETRY_MS = 2000; // If the serial number / IMEI read fails, wait this long before the next
const size_t SERIAL1_RX_BUFFER_SIZE = 4096;   // The e-Paper update blocks the loop for a while: a large buffer holds the 9604 data

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_NAV_CENTER = 2;   // P02 - Nav Switch CENTER (low when pressed). Hold at start-up: new WiFi password
const uint8_t EXP_BUZZER = 8;       // P10
const uint8_t EXP_RB_PWR_ON_IN = 9; // P11 - RockBLOCK On/Off input. Driving it high toggles the 9604 power
const uint8_t EXP_RB_RESET = 10;    // P12 - RockBLOCK manual reset FET gate. Driving it high resets the 9604
const uint8_t EXP_RGB_B = 11;       // P13
const uint8_t EXP_RGB_R = 12;       // P14
const uint8_t EXP_RGB_G = 13;       // P15
const uint8_t EXP_RB_ISO = 14;      // P16 - ~OE of the RockBLOCK signal switches. Low connects the 9604 signals
const uint8_t EXP_NUM_PINS = 16;

// WiFi Access Point
const IPAddress AP_IP(192, 168, 4, 1);
const char *AP_URL = "http://192.168.4.1/";
const int AP_CHANNEL = 1;
const int AP_MAX_STATIONS = 4;
const uint16_t DNS_PORT = 53;

// The 9604. No power or reset pin (-1): the pin write callbacks are used instead. maxInitTries is 0: each begin() is a
// single, quick attempt (see Example20_9604_NMEA_RMC)
SFE_IRIDIUM_9604 myModule(-1, -1, 0);

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

EPaperText ePaper;

DNSServer dnsServer;
AsyncWebServer server(80);
AsyncWebSocket ws("/ws");

SbdPortal::Portal portal; // The shared state, the connections and the command queue (see SbdPortal.h)

// The IP address the DHCP server gave each station, so its web page connections can be closed when it leaves: they
// would otherwise stay open (and keep the 'write' privileges) until TCP gives up, minutes later.
// Kept in RAM only. (The station MAC and IP addresses are not printed: they are personal data)
struct StationIp
{
  uint8_t mac[6];
  uint32_t ip;
};
StationIp stationIps[AP_MAX_STATIONS * 2];
uint32_t departedIps[AP_MAX_STATIONS * 2]; // Stations which have left: loop() closes their connections
portMUX_TYPE stationMux = portMUX_INITIALIZER_UNLOCKED;

// The most recent RMC fields, copied by rmcCallback()
struct
{
  char time[16]; // hhmmss.ss (UTC)
  char date[8];  // ddmmyy (UTC)
  char lat[16];  // Latitude in degrees (the library converts ddmm.mmmmm to degrees). Empty if no fix
  char NS[2];    // N or S
  char lon[16];  // Longitude in degrees. Empty if no fix
  char EW[2];    // E or W
} rmc;
bool rmcReceived = false;

// The SBD receive (MT) buffer and its length. They must stay valid until the SBD callback fires: they are global
uint8_t mtBuffer[SbdPortal::MT_MAX_LENGTH];
size_t mtLength = 0;
bool sbdSessionRunning = false;
bool nmeaRestorePending = false; // The NMEA RMC messages are turned off during each SBD session: turn them back on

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

// Is the Nav Switch CENTER button pressed? (Low when pressed)
bool centerPressed()
{
  return io.digitalRead(EXP_NAV_CENTER) == LOW;
}

// Library callback: write the 9604 PWR_ON pin. state is the level the 9604 PWR_ON pin should see:
// false = pull PWR_ON low (asserted); true = release PWR_ON.
// On the Shield, driving RB_PWR_ON_IN high turns on a FET on the RockBLOCK which pulls PWR_ON low
void powerOnPinWrite(bool state)
{
  io.digitalWrite(EXP_RB_PWR_ON_IN, state ? LOW : HIGH);
}

// Library callback: write the 9604 RESET pin. state is the level the 9604 RESET_N pin should see.
// On the Shield, driving RB_RESET high turns on FET Q5, which pulls the RockBLOCK manual reset (~MR) low
void resetPinWrite(bool state)
{
  io.digitalWrite(EXP_RB_RESET, state ? LOW : HIGH);
}

// Show a progress line on the e-Paper display (and the Serial Monitor)
void showProgress(const char *text)
{
  ePaper.printf("%s", text);
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}

// Callback: rmcCallback is called by bufferedPoll (via checkCallbacks) when a new RMC message has arrived.
// Copy the fields. loop() passes them to the web page
void rmcCallback(SparkFun_Iridium_9604::nmeaCallbackDataCommon_t *theData)
{
  SparkFun_Iridium_9604::nmeaMessage *msg = myModule.getNmeaMessagePtr(theData);

  strlcpy(rmc.time, myModule.getNmeaMessageFieldCallback(msg, "time").c_str(), sizeof(rmc.time));
  strlcpy(rmc.date, myModule.getNmeaMessageFieldCallback(msg, "date").c_str(), sizeof(rmc.date));
  strlcpy(rmc.lat, myModule.getNmeaMessageFieldCallback(msg, "lat").c_str(), sizeof(rmc.lat));
  strlcpy(rmc.NS, myModule.getNmeaMessageFieldCallback(msg, "NS").c_str(), sizeof(rmc.NS));
  strlcpy(rmc.lon, myModule.getNmeaMessageFieldCallback(msg, "lon").c_str(), sizeof(rmc.lon));
  strlcpy(rmc.EW, myModule.getNmeaMessageFieldCallback(msg, "EW").c_str(), sizeof(rmc.EW));

  rmcReceived = true;
}

// Describe the result of an SBD session, for the web page status box
std::string sbdResultText(IRIDIUM_9604_error_t status, const IRIDIUM_9604_sbd_session_t *session)
{
  char buf[200];
  if (session != nullptr)
  {
    char result[48];
    if (status == IRIDIUM_9604_SUCCESS)
      snprintf(result, sizeof(result), "Success");
    else if (status == IRIDIUM_9604_ERROR_SBD_RX_OVERFLOW)
      snprintf(result, sizeof(result), "Message too long (truncated)");
    else if ((session->mtStatus == 1) && (status != IRIDIUM_9604_ERROR_SBD_SESSION_FAILED))
      snprintf(result, sizeof(result), "Failed reading the MT message (error %d)", (int)status);
    else
      snprintf(result, sizeof(result), "Failed (error %d)", (int)status);
    snprintf(buf, sizeof(buf), "%s - MO status %d (%s), MOMSN %d, MT status %d, MT length %d, MT queued %d",
                  result, session->moStatus, myModule.getSBDErrorString(session->moStatus), session->moMSN,
                  session->mtStatus, session->mtLength, session->mtQueued);
  }
  else if (status == IRIDIUM_9604_ERROR_TIMEOUT)
    snprintf(buf, sizeof(buf), "Failed - the SBD session timed out");
  else if (status == IRIDIUM_9604_ERROR_SBD_CANCELLED)
    snprintf(buf, sizeof(buf), "Cancelled");
  else if (status == IRIDIUM_9604_ERROR_ERROR)
    snprintf(buf, sizeof(buf), "Failed - the 9604 returned an error: %s", myModule.getLastErrorText());
  else
    snprintf(buf, sizeof(buf), "Failed - error %d", (int)status);
  return std::string(buf);
}

// The SBD session callback. bufferedPoll calls this when the SBD session is complete. If a message was received,
// the library has already read it into mtBuffer (and set mtLength)
void sbdCallback(IRIDIUM_9604_error_t status, const IRIDIUM_9604_sbd_session_t *session)
{
  sbdSessionRunning = false;
  nmeaRestorePending = true; // loop() turns the NMEA RMC messages back on
  std::string text = sbdResultText(status, session);
  Serial.printf("SBD session complete: %s\r\n", text.c_str());

  bool received = (session != nullptr) && (session->mtStatus == 1) && (mtLength > 0) &&
                  ((status == IRIDIUM_9604_SUCCESS) || (status == IRIDIUM_9604_ERROR_SBD_RX_OVERFLOW));
  if (received)
  {
    std::string mt;
    bool isHex;
    SbdPortal::formatMT(mtBuffer, mtLength, mt, isHex);
    Serial.printf("MT message received: %u bytes (%s): %s\r\n", (unsigned)mtLength, isHex ? "ASCII-encoded hex" : "text",
                  mt.c_str());
  }
  int waiting = myModule.getWaitingMessageCount();
  Serial.printf("Messages waiting at the gateway: %d\r\n", waiting);
  portal.setSessionResult(text, waiting, received ? mtBuffer : nullptr, mtLength);
}

// Start an SBD session for a command from the web page. The session runs in the background: sbdCallback is called
// when it is complete. An empty message (CMD_CHECK) is a mailbox check: the library clears the MO buffer first
void startSbdSession(const SbdPortal::Command &cmd)
{
  mtLength = sizeof(mtBuffer); // In: the buffer size. The library sets it to the number of bytes received
  const char *message = (cmd.type == SbdPortal::CMD_SEND) ? cmd.msg : nullptr;

  // A message of only pairs of HEX digits ("0"-"9", "A"-"F") is sent as binary (see SbdPortal::hexToBinary)
  static uint8_t binary[SbdPortal::MO_MAX_LENGTH];
  size_t binaryLength = 0;
  bool isBinary = SbdPortal::hexToBinary(message, binary, sizeof(binary), binaryLength);
  if (message == nullptr)
    Serial.println("Starting an SBD session (check for messages)");
  else if (isBinary)
    Serial.printf("Starting an SBD session (send %u bytes as binary, and receive)\r\n", (unsigned)binaryLength);
  else
    Serial.printf("Starting an SBD session (send %u characters as text, and receive)\r\n", (unsigned)strlen(message));

  // Turn off the NMEA messages (URCs) during the session. The callback asks loop() to turn them back on
  if (myModule.disableAllNMEA() != IRIDIUM_9604_SUCCESS)
    Serial.println("Unable to turn off the NMEA messages. Continuing anyway...");

  IRIDIUM_9604_error_t err = isBinary ? myModule.sendReceiveSBDBinary(binary, binaryLength, mtBuffer, &mtLength)
                                      : myModule.sendReceiveSBDText(message, mtBuffer, &mtLength);
  if (err == IRIDIUM_9604_SUCCESS)
    sbdSessionRunning = true;
  else
  {
    char buf[96];
    snprintf(buf, sizeof(buf), "Failed - the SBD session could not be started (error %d)", (int)err);
    Serial.printf("SBD session complete: %s\r\n", buf);
    nmeaRestorePending = true;
    portal.setSessionResult(std::string(buf), myModule.getWaitingMessageCount(), nullptr, 0);
  }
}

// Add the security headers to a response.
// Content-Security-Policy: only the page's own files, and the WebSocket on the Access Point
void addSecurityHeaders(AsyncWebServerResponse *response)
{
  response->addHeader("Content-Security-Policy",
                      "default-src 'self'; connect-src 'self' ws://192.168.4.1; img-src 'self'; "
                      "object-src 'none'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
  response->addHeader("X-Content-Type-Options", "nosniff");
  response->addHeader("Referrer-Policy", "no-referrer");
  response->addHeader("Cache-Control", "no-cache");
}

// Redirect to the portal page. Used for every unknown URL - including the operating system connectivity checks
// (e.g. Android /generate_204, Apple /hotspot-detect.html, Windows /connecttest.txt) - so the portal opens automatically
void redirectToPortal(AsyncWebServerRequest *request)
{
  AsyncWebServerResponse *response = request->beginResponse(302, "text/plain", "");
  response->addHeader("Location", AP_URL);
  addSecurityHeaders(response);
  request->send(response);
}

// Serve one of the embedded (gzip-compressed) web page files
void serveAsset(AsyncWebServerRequest *request, const WebAssets::Asset *asset)
{
  // Requests for any other host name (e.g. a connectivity check) go to the portal - so the page always comes
  // from 192.168.4.1, which the Content-Security-Policy and the WebSocket expect
  if (request->host() != AP_IP.toString())
  {
    redirectToPortal(request);
    return;
  }
  AsyncWebServerResponse *response = request->beginResponse(200, asset->contentType, asset->data, asset->length);
  response->addHeader("Content-Encoding", "gzip");
  addSecurityHeaders(response);
  request->send(response);
}

// WiFi events (called from the WiFi event task)
void onWiFiEvent(arduino_event_id_t event, arduino_event_info_t info)
{
  const int numSlots = sizeof(stationIps) / sizeof(stationIps[0]);
  if (event == ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED)
  {
    portENTER_CRITICAL(&stationMux);
    int slot = 0;
    for (int i = 0; i < numSlots; i++)
    {
      if (memcmp(stationIps[i].mac, info.wifi_ap_staipassigned.mac, 6) == 0)
      {
        slot = i; // This station again
        break;
      }
      if (stationIps[i].ip == 0)
        slot = i; // A free slot
    }
    memcpy(stationIps[slot].mac, info.wifi_ap_staipassigned.mac, 6);
    stationIps[slot].ip = info.wifi_ap_staipassigned.ip.addr;
    portEXIT_CRITICAL(&stationMux);
  }
  else if (event == ARDUINO_EVENT_WIFI_AP_STACONNECTED)
    Serial.println("A station has connected to the Access Point");
  else if (event == ARDUINO_EVENT_WIFI_AP_STADISCONNECTED)
  {
    Serial.println("A station has disconnected from the Access Point");
    portENTER_CRITICAL(&stationMux);
    for (int i = 0; i < numSlots; i++)
    {
      if ((stationIps[i].ip != 0) && (memcmp(stationIps[i].mac, info.wifi_ap_stadisconnected.mac, 6) == 0))
      {
        for (int j = 0; j < numSlots; j++)
        {
          if (departedIps[j] == 0)
          {
            departedIps[j] = stationIps[i].ip; // loop() closes its connections
            break;
          }
        }
        memset(&stationIps[i], 0, sizeof(stationIps[i]));
      }
    }
    portEXIT_CRITICAL(&stationMux);
  }
}

// Close the web page connections of the stations which have left the Access Point. This frees the 'write'
// privileges if one of them had them
void closeDepartedConnections()
{
  const int numSlots = sizeof(departedIps) / sizeof(departedIps[0]);
  for (int j = 0; j < numSlots; j++)
  {
    portENTER_CRITICAL(&stationMux);
    uint32_t ip = departedIps[j];
    departedIps[j] = 0;
    portEXIT_CRITICAL(&stationMux);
    if (ip == 0)
      continue;
    for (auto &client : ws.getClients())
    {
      if ((client.status() == WS_CONNECTED) && ((uint32_t)client.remoteIP() == ip))
        client.close();
    }
  }
}

// WebSocket events. These are called from the AsyncTCP task, not loop(): SbdPortal.h protects the shared state
// with a mutex, and only queues the commands. The 9604 is only ever used from loop()
void onWsEvent(AsyncWebSocket *server, AsyncWebSocketClient *client, AwsEventType type, void *arg, uint8_t *data,
               size_t len)
{
  if (type == WS_EVT_CONNECT)
  {
    std::string hello;
    if (!portal.onOpen(client->id(), hello))
    {
      Serial.println("Web page rejected: too many connections");
      client->text("{\"t\":\"full\"}");
      client->close();
      return;
    }
    bool canWrite = (hello.find("\"write\":true") != std::string::npos);
    Serial.printf("Web page connected (client %u): %s\r\n", (unsigned)client->id(),
                  canWrite ? "'write' privileges" : "read only");
    client->text(hello.c_str());
    client->text(portal.stateJson().c_str());
  }
  else if (type == WS_EVT_DISCONNECT)
  {
    if (portal.onClose(client->id()))
      Serial.printf("Web page disconnected (client %u)\r\n", (unsigned)client->id());
  }
  else if (type == WS_EVT_DATA)
  {
    AwsFrameInfo *info = (AwsFrameInfo *)arg;
    std::string reject;
    // Only single-frame text messages are accepted. (The commands are small)
    if (!info->final || (info->index != 0) || (info->len != len) || (info->opcode != WS_TEXT))
    {
      client->text("{\"t\":\"reject\",\"msg\":\"Invalid command\"}");
      return;
    }
    if (!portal.onMessage(client->id(), (const char *)data, len, reject))
      client->text(reject.c_str());
    // Accepted commands are carried out by loop(). The new state is sent to all of the pages from there
  }
}

void setup()
{
  // ---- Start the 9604: exactly as Example20_9604_NMEA_RMC

  // Disable the RockBLOCK supercapacitor charger (RB_~CHG_EN high) until the RockBLOCK signals are configured
  pinOutputHigh(RB_CHG_EN);

  // Start Serial1 on the RockBLOCK pins now, so TXD1 (RB_TXDI) idles high from the start
  Serial1.setRxBufferSize(SERIAL1_RX_BUFFER_SIZE);
  Serial1.begin(MODULE_BAUD, SERIAL_8N1, SERIAL1_RX, SERIAL1_TX); // baud, config, RX pin, TX pin
  gpio_pullup_en((gpio_num_t)SERIAL1_RX); // The bus switch only passes about 2.3 - 2.5V: pull RXD1 up to 3.3V

  // Deselect all of the devices on the shared SPI bus
  pinOutputHigh(EXT_CS_1);
  pinOutputHigh(EXT_CS_2);
  pinOutputHigh(SD_CS);
  pinOutputHigh(EP_CS);

  // Enable peripheral power - for the e-Paper display
  pinOutputHigh(VP_EN);

  delay(1000); // Let the power stabilize, and give the native USB serial port time to enumerate

  Serial.begin(115200);
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example21_9604_Satellite_SBD_WiFi_Gateway");

  // Start SPI and the e-Paper display
  SPI.begin(SPI_SCLK, SPI_POCI, SPI_PICO);
  if (ePaper.begin(EP_CS, EP_DC, EP_RES, EP_BUSY) == false)
  {
    Serial.println("e-Paper begin failed. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("e-Paper begin success");
  ePaper.clearScreen(); // Full update. This also sets the background for the partial updates
  ePaper.deepSleep();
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
  expanderOutputLow(EXP_RGB_R); // RGB LED and buzzer off
  expanderOutputLow(EXP_RGB_G);
  expanderOutputLow(EXP_RGB_B);
  expanderOutputLow(EXP_BUZZER);
  expanderOutputLow(EXP_RB_PWR_ON_IN); // Do not toggle the 9604 power
  expanderOutputLow(EXP_RB_RESET);     // Do not reset the 9604
  expanderOutputLow(EXP_RB_ISO);       // Connect the RockBLOCK 9604 signals to the ESP32-S3
  Serial.println("TCA9555 configured. RockBLOCK signals connected");

  // Factory reset: is the Nav Switch CENTER button being held down? (It is checked again before the password is read)
  bool newPassword = centerPressed();

  // Enable the RockBLOCK supercapacitor charger (RB_~CHG_EN low)
  digitalWrite(RB_CHG_EN, LOW);
  Serial.println("RockBLOCK supercapacitor charger enabled");

  // Pass the PWR_ON and RESET pin write callbacks to the library
  myModule.setPowerOnPinWriteCallback(&powerOnPinWrite);
  myModule.setResetPinWriteCallback(&resetPinWrite);

  // Give the supercapacitors time to charge
  showProgress("Waiting 10 secs");
  delay(CHARGE_WAIT_MS);

  // Turn the 9604 on: pulse PWR_ON, as in the library's Satellite_Example5_Sleep
  showProgress("Power on 9604");
  myModule.modulePowerOn();
  delay(MODULE_START_MS);

  showProgress("Begin 9604 comms");

  // Try to begin communication with the 9604 until it responds. Pulse PWR_ON again every POWER_ON_RETRY_ATTEMPTS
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

  // ---- Satellite, GNSS and the serial number

  // SBD needs the satellite RAT. setRAT does nothing if the satellite RAT is already selected.
  // (If the RAT does need to be changed, setRAT reboots the module - which takes a few seconds)
  while (myModule.setRAT(IRIDIUM_9604_RAT_SATELLITE) != IRIDIUM_9604_SUCCESS)
  {
    Serial.println("Unable to select the satellite RAT. Retrying...");
    delay(5000);
  }
  Serial.println("Satellite RAT selected");

  // Turn the GNSS on, enable the RMC message as a URC, and register the RMC callback (as Example20)
  if (myModule.gpsPower(true) != IRIDIUM_9604_SUCCESS)
    Serial.println("gpsPower failed! Continuing anyway...");
  if (myModule.setNMEAoutput("RMC", 1, IRIDIUM_9604_NMEA_OUTPUT_URC) != IRIDIUM_9604_SUCCESS)
    Serial.println("setNMEAoutput failed!");
  myModule.setNmeaCallbackPtr("RMC", &rmcCallback);

  // Read the satellite serial number and IMEI. Keep retrying: the Access Point is never started without them
  String serialNumber, imei;
  while (true)
  {
    IRIDIUM_9604_error_t err = myModule.getSatelliteSerialNumber(&serialNumber, &imei);
    if ((err == IRIDIUM_9604_SUCCESS) && (serialNumber.length() > 0) && (imei.length() == 15))
      break;
    Serial.println("Unable to read the satellite serial number and IMEI. Retrying...");
    delay(SERIAL_NUMBER_RETRY_MS);
  }
  String ssid = "RB9604_" + serialNumber;
  Serial.printf("Satellite serial number: %s\r\n", serialNumber.c_str());

  // ---- The WiFi password

  newPassword = newPassword || centerPressed();
  if (newPassword)
    Serial.println("Nav Switch CENTER is held down: generating a new WiFi password (factory reset)");
  char password[SbdPortal::PASSWORD_LENGTH + 1];
  bool generated = false;
  if (!SbdPortal::loadOrCreatePassword(imei.c_str(), newPassword, password, &generated))
  {
    Serial.println("Unable to read or store the WiFi password (NVS). Freezing...");
    while (1)
      delay(1000);
  }
  // Do not print the password to the console: it is only shown on the e-Paper display
  Serial.println(generated ? "A new WiFi password has been generated and stored" : "WiFi password read from NVS");

  // ---- The WiFi Access Point

  if (!portal.begin(ssid.c_str()))
  {
    Serial.println("Out of memory. Freezing...");
    while (1)
      delay(1000);
  }

  WiFi.persistent(false); // Do not store the WiFi configuration in flash
  WiFi.onEvent(onWiFiEvent); // Station connected / IP address assigned / disconnected
  WiFi.mode(WIFI_AP);     // Access Point only: no station mode
  // Address, gateway, subnet, first DHCP address, and the DNS server which DHCP offers: the Shield itself, so every
  // name leads to the portal
  WiFi.softAPConfig(AP_IP, AP_IP, IPAddress(255, 255, 255, 0), IPAddress(192, 168, 4, 2), AP_IP);
  if (!WiFi.softAP(ssid.c_str(), password, AP_CHANNEL, 0, AP_MAX_STATIONS))
  {
    Serial.println("Unable to start the WiFi Access Point. Freezing...");
    while (1)
      delay(1000);
  }

  // Use WPA2 / WPA3 mixed mode (WPA2-PSK and WPA3-SAE), with Protected Management Frames available.
  // (WiFi.softAP starts the Access Point with WPA2-PSK)
  wifi_config_t apConfig;
  esp_wifi_get_config(WIFI_IF_AP, &apConfig);
  apConfig.ap.authmode = WIFI_AUTH_WPA2_WPA3_PSK;
  apConfig.ap.pmf_cfg.required = false; // WPA2 devices do not need PMF. WPA3 devices use it
  apConfig.ap.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
  if (esp_wifi_set_config(WIFI_IF_AP, &apConfig) == ESP_OK)
    Serial.println("WiFi Access Point started: WPA2 / WPA3");
  else
    Serial.println("WiFi Access Point started: WPA2 (WPA3 is not available)");
  Serial.printf("SSID: %s  IP: %s\r\n", ssid.c_str(), WiFi.softAPIP().toString().c_str());

  // Show the SSID and password on the e-Paper display. Echo is turned off, so the password is not printed
  ePaper.setEcho(false);
  ePaper.printf("SSID:");
  ePaper.printf("%s", ssid.c_str());
  ePaper.printf("Password:");
  ePaper.printf("%s", password);
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
  memset(password, 0, sizeof(password));

  // ---- The captive portal: DNS server, web server and WebSocket

  dnsServer.setErrorReplyCode(DNSReplyCode::NoError);
  dnsServer.start(DNS_PORT, "*", AP_IP); // Every name points to the Shield

  ws.onEvent(onWsEvent);
  server.addHandler(&ws);
  for (size_t i = 0; i < WebAssets::NUM_ASSETS; i++)
  {
    const WebAssets::Asset *asset = &WebAssets::ASSETS[i];
    server.on(asset->path, HTTP_GET, [asset](AsyncWebServerRequest *request) { serveAsset(request, asset); });
  }
  server.onNotFound(redirectToPortal);
  server.begin();

  // The SBD sessions run in the background: sbdCallback is called when each one is complete
  myModule.setSBDCallback(&sbdCallback);

  Serial.println("Ready. Connect to the WiFi Access Point: the web page opens automatically (or browse to http://192.168.4.1/)");
}

void loop()
{
  dnsServer.processNextRequest(); // Answer the DNS queries

  myModule.bufferedPoll(); // Process the URCs: calls rmcCallback, and sbdCallback when an SBD session is complete

  // Pass the latest RMC data to the web pages
  if (rmcReceived)
  {
    rmcReceived = false;
    portal.setRMC(rmc.time, rmc.date, rmc.lat, rmc.NS, rmc.lon, rmc.EW);
  }

  // Turn the NMEA RMC messages back on when the SBD session is complete (they are off during the session)
  if (nmeaRestorePending && !sbdSessionRunning)
  {
    nmeaRestorePending = false;
    if (myModule.setNMEAoutput("RMC", 1, IRIDIUM_9604_NMEA_OUTPUT_URC) != IRIDIUM_9604_SUCCESS)
      Serial.println("Unable to turn the NMEA RMC messages back on");
  }

  // Start an SBD session for a command from the web page. (The web page connection was checked by SbdPortal)
  SbdPortal::Command cmd;
  if (!sbdSessionRunning && portal.nextCommand(cmd))
    startSbdSession(cmd);

  // Send the state to every page when it has changed
  if (portal.takeChanged())
    ws.textAll(portal.stateJson().c_str());

  closeDepartedConnections(); // Close the connections of stations which have left the Access Point
  ws.cleanupClients();        // Close the oldest connections if there are too many, and free the closed ones

  delay(10);
}
