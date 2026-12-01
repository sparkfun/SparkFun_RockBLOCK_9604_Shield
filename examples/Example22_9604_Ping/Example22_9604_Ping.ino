/*
  SparkFun RockBLOCK 9604 Shield - Example22_9604_Ping

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, December 2026.

  This example tests the RockBLOCK 9604 LTE-M (Cat M1) data connection. The Shield must be mounted on the
  RockBLOCK 9604, and the RockBLOCK must have a SIM card with a data plan.

  It is Example8_Ping from the SparkFun Iridium 9604 Library, adapted for the Shield:
    * The 9604 is connected and turned on as in Example20_9604_NMEA_RMC: the RockBLOCK signals are connected
      (RB_ISO), the supercapacitor charger is enabled, the library is given PWR_ON / RESET callbacks (via the
      TCA9555), the example waits 10 seconds, pulses PWR_ON, and retries begin() until the 9604 responds
    * The ESP32-S3 talks to the 9604 on Serial1: TXD1 (GPIO17) to the 9604 TXDI, RXD1 (GPIO18) from the 9604 RXDO
    * The LTE Cat M1 RAT is selected (setRAT does nothing if it is already selected)
    * The 9604 has only just been turned on, so the example waits (up to 3 minutes) for it to register on the
      network, instead of stopping straight away as the library example does
    * The PDP context used by the 9604 internal TCP/IP stack (AT+UDCONF=19, normally cid 1) is checked, and
      activated if needed. (See the library Example7_CheckPDPContext)
    * You enter the name (or IP address) of a server on the Serial Monitor. The 9604 pings it (AT+UPING) and the
      library calls processPingResult() for each +UUPING result URC

  Each Ping result is printed on the Serial Monitor, and on the e-Paper display in this form:

      server name
      IP address
      RTT 123 ms
      TTL 52

  The server name is cut to 18 characters if it is longer.

  Set the Serial Monitor line ending to "Carriage return". Each character you type is echoed.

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
#include <ctype.h>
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

// Wait this long for the 9604 to register on the network
const unsigned long REGISTRATION_TIMEOUT_MS = 180000;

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

// The Ping results, queued by processPingResult(). The 9604 sends the four results about one second apart, but an e-Paper
// update takes longer than that. So several results can arrive in a single bufferedPoll(): queue them all
struct pingResult_t
{
  int retry;     // The ping number
  int size;      // The ping size in bytes
  char host[64]; // The remote host name
  char ip[16];   // The remote IP address
  int ttl;       // Time To Live (hops)
  long rtt;      // Round Trip Time (ms)
};

#define PING_QUEUE_SIZE 8
pingResult_t pingQueue[PING_QUEUE_SIZE];
volatile int pingQueueHead = 0; // The next result is written here
volatile int pingQueueTail = 0; // The next result is read from here. The queue is empty when head == tail

String pingMe = ""; // The name of the server we are going to ping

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

// Callback: processPingResult is called by bufferedPoll when a +UUPING result URC arrives.
// Queue the result, so it can be printed and displayed in loop()
void processPingResult(int retry, int p_size, String remote_hostname, IPAddress ip, int ttl, long rtt)
{
  int next = (pingQueueHead + 1) % PING_QUEUE_SIZE;
  if (next == pingQueueTail) // Queue full? Discard the result
    return;
  pingResult_t *r = &pingQueue[pingQueueHead];
  r->retry = retry;
  r->size = p_size;
  strlcpy(r->host, remote_hostname.c_str(), sizeof(r->host));
  snprintf(r->ip, sizeof(r->ip), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
  r->ttl = ttl;
  r->rtt = rtt;
  pingQueueHead = next;
}

// Print one Ping result to the Serial Monitor and the e-Paper display
void showPing(const pingResult_t &pingResult)
{
  Serial.printf("\r\nPing Result:  Retry #:%d  Ping Size (Bytes):%d  Remote Host:\"%s\"  IP Address:\"%s\"  Time To Live (hops):%d  Round Trip (ms):%ld\r\n",
                pingResult.retry, pingResult.size, pingResult.host, pingResult.ip, pingResult.ttl, pingResult.rtt);

  // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
  // Each line is also echoed to the Serial Monitor
  ePaper.printf("%.18s", pingResult.host);
  ePaper.printf("%s", pingResult.ip);
  ePaper.printf("RTT %ld ms", pingResult.rtt);
  ePaper.printf("TTL %d", pingResult.ttl);

  // Send the four lines to the display (partial update), then deep sleep
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}

// Print one line on the e-Paper display (and the Serial Monitor)
void showLine(const char *line)
{
  ePaper.printf("%s", line);
  if (!ePaper.update())
    Serial.println("Display update timed out");
  ePaper.deepSleep();
}

// Stop here forever
void freeze(const char *message)
{
  Serial.println(message);
  while (1)
    delay(1000);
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
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example22_9604_Ping");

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

  // Set a callback to process the Ping results
  myModule.setPingCallback(&processPingResult);

  showLine("Enter server name");
  Serial.println();
  Serial.println("*** Set the Serial Monitor line ending to Carriage Return ***");
  Serial.println();
  Serial.println("Enter the name of the server you want to ping (followed by CR / Carriage Return): ");
}

void loop()
{
  if (Serial.available())
  {
    char c = Serial.read();
    if (c == '\r') // Carriage Return: ping the server
    {
      Serial.println();
      if (pingMe.length() > 0)
      {
        Serial.print("Pinging ");
        Serial.println(pingMe);
        myModule.ping(pingMe); // Use the default parameters: 4 pings of 32 bytes. Timeout 5 seconds. TTL 32
      }
      pingMe = ""; // Clear the server name for the next try
    }
    else if (((c == '\b') || (c == 0x7F)) && (pingMe.length() > 0)) // Backspace / Delete
    {
      pingMe.remove(pingMe.length() - 1);
      Serial.print("\b \b");
    }
    else if (isprint(c)) // Ignore LF and any other non-printable characters
    {
      pingMe += c;
      Serial.write(c); // Echo it. (Terminals like Tera Term do not echo locally by default)
    }
  }

  myModule.bufferedPoll(); // Process the +UUPING URCs. This calls processPingResult

  if (pingQueueTail != pingQueueHead) // Print and display the next queued result
  {
    showPing(pingQueue[pingQueueTail]);
    pingQueueTail = (pingQueueTail + 1) % PING_QUEUE_SIZE;
  }

  delay(1);
}
