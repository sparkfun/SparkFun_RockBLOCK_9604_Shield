/*
  SparkFun RockBLOCK 9604 Shield - Example23_9604_GNSS_NTRIP_Caster (ESP-IDF)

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
    * The ESP32-S3 talks to the 9604 on UART1: TXD1 (GPIO17) to the 9604 TXDI, RXD1 (GPIO18) from the 9604 RXDO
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
      console to close the connection, and again to reopen it. The console input is read directly from the
      USB Serial/JTAG receive FIFO, as in Example06_Serial1Loopback

  Each time a NAV-PVT message arrives, the latitude, longitude, height, fix type, RTK carrier solution and
  horizontal accuracy estimate are printed on the console, and on the e-Paper display in this form:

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
  The display update blocks the loop for a while, so the UART1 receive buffer is 4096 bytes:
  it holds the RTCM data until bufferedPoll() can read it.

  Set the NTRIP Caster host, port, mount point, user name and password with idf.py menuconfig
  ("Example Configuration").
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

  Uses the sparkfun/sparkfun_iridium_9604_library, sparkfun/sparkfun_u-blox_gnss_v4, sparkfun/sparkfun_ssd168x_library
  and espressif/esp_io_expander_tca95xx_16bit components (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <string>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "hal/usb_serial_jtag_ll.h"
#include "mbedtls/base64.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_u-blox_GNSS_v4.h"
#include "SparkFun_Iridium_9604.h"
#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"

// The NMEA message types, SfeIPAddress, etc. are inside namespace SparkFun_Iridium_9604
using namespace SparkFun_Iridium_9604;

static const char *TAG = "Example23_9604_GNSS_NTRIP_Caster";

#define PIN_EXT_CS_1 GPIO_NUM_1    // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2    // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4       // VP_EN       : High enables 3.3V_P (e-Paper display, Qwiic) and the Qwiic I2C level shifter (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5     // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6      // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7       // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8     // SDA - main I2C bus (TCA9555 and Qwiic)
#define PIN_I2C_SCL GPIO_NUM_9     // SCL - main I2C bus (TCA9555 and Qwiic)
#define PIN_SD_CS GPIO_NUM_10      // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11   // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12   // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13   // SPI POCI (MISO)
#define PIN_EP_CS GPIO_NUM_15      // e-Paper CS# (chip select)
#define PIN_SERIAL1_TX GPIO_NUM_17 // TXD1 - to the RockBLOCK TXDI (via U2)
#define PIN_SERIAL1_RX GPIO_NUM_18 // RXD1 - from the RockBLOCK RXDO (via U16)
#define PIN_RB_CHG_EN GPIO_NUM_21  // RB_~CHG_EN  : RockBLOCK supercapacitor charger enable - active low. High disables the charger

#define MODULE_UART UART_NUM_1          // "Serial1"
#define MODULE_BAUD 115200              // The 9604 defaults to 115200 baud
#define MODULE_UART_RX_BUFFER_SIZE 4096 // The e-Paper update blocks the loop for a while: a large buffer holds the 9604 data until it can be read
#define CHARGE_WAIT_MS 10000            // Wait for the supercapacitors to charge before the first begin attempt
#define MODULE_START_MS 5000            // After modulePowerOn(), give the 9604 this long to start (as in the library's Satellite_Example5_Sleep)
#define BEGIN_RETRY_MS 1000             // If a begin attempt fails, wait this long before the next
#define POWER_ON_RETRY_ATTEMPTS 10      // After this many failed begin attempts, pulse PWR_ON again
#define REGISTRATION_TIMEOUT_MS 180000  // Wait this long for the 9604 to register on the network
#define MAX_TIME_BEFORE_HANGUP_MS 20000 // If we fail to get any RTCM data for 20s, then disconnect from the caster

#define SHARED_SPI_HOST SPI2_HOST

#define TCA9555_ADDRESS 0x20

#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8        // P10
#define EXP_RB_PWR_ON_IN IO_EXPANDER_PIN_NUM_9  // P11 - RockBLOCK On/Off input. Driving it high toggles the 9604 power
#define EXP_RB_RESET IO_EXPANDER_PIN_NUM_10     // P12 - RockBLOCK manual reset FET gate. Driving it high resets the 9604
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11        // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12        // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13        // P15
#define EXP_RB_ISO IO_EXPANDER_PIN_NUM_14       // P16 - ~OE of the RockBLOCK signal switches. Low connects the 9604 signals
#define EXP_LED_BUZZER ((uint32_t)(EXP_BUZZER | EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))
#define EXP_RB_CONTROL ((uint32_t)(EXP_RB_PWR_ON_IN | EXP_RB_RESET))
#define EXP_ALL_PINS 0xFFFFUL

// The 9604. The Shield does not connect the 9604 power and reset pins to the ESP32-S3 (they are on the TCA9555),
// so the library is not given a power or reset pin (-1). The pin write callbacks are used instead (see below).
// maxInitTries is 0: each begin() is a single, quick attempt at MODULE_BAUD. With the default of 9, a failed begin()
// can take minutes - and, because the library can now drive PWR_ON, it would also try power-cycling the 9604.
// The loop in app_main() retries until the 9604 responds
static SFE_IRIDIUM_9604 myModule(-1, -1, 0);

static EPaperText ePaper;

static SFE_UBLOX_GNSS myGNSS; // The external u-blox GNSS module - connected via Qwiic (I2C)

static esp_io_expander_handle_t expander = NULL; // The TCA9555

// The NTRIP caster - set these in menuconfig
static const char casterHost[] = CONFIG_EXAMPLE_CASTER_HOST;
static const uint16_t casterPort = CONFIG_EXAMPLE_CASTER_PORT;
static const char casterUser[] = CONFIG_EXAMPLE_CASTER_USER;
static const char casterUserPW[] = CONFIG_EXAMPLE_CASTER_PASSWORD;
static const char mountPoint[] = CONFIG_EXAMPLE_MOUNT_POINT;

static volatile int socketNum = -1;          // The TCP socket number. -1 indicates invalid/closed socket
static volatile bool connectionOpen = false; // Flag to indicate if the connection to the NTRIP Caster is open
static volatile uint32_t lastReceivedRTCM_ms; // Record when data last arrived - so we can time out if required

// The most recent NAV-PVT fields, copied by print_pvt_data()
static struct
{
    int32_t lat;      // Latitude: degrees * 1e-7
    int32_t lon;      // Longitude: degrees * 1e-7
    int32_t hMSL;     // Height above mean sea level: mm
    uint8_t fixType;  // Fix type
    uint8_t carrSoln; // Carrier solution
    uint32_t hAcc;    // Horizontal accuracy estimate: mm
} pvt;

static volatile bool pvtReceived = false;

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

// Configure a pin as an output and drive it high, without a low glitch
static void pin_output_high(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_level(pin, 1); // Set the level before making the pin an output
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);
}

// Create the I2C master bus (for the TCA9555)
static i2c_master_bus_handle_t create_i2c_bus(void)
{
    i2c_master_bus_config_t bus_cfg = {};
    bus_cfg.i2c_port = I2C_NUM_0;
    bus_cfg.sda_io_num = PIN_I2C_SDA;
    bus_cfg.scl_io_num = PIN_I2C_SCL;
    bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt = 7;
    bus_cfg.flags.enable_internal_pullup = true; // The Shield has 2.2k pull-ups too (JP5)
    i2c_master_bus_handle_t i2c_bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &i2c_bus));
    return i2c_bus;
}

// Configure TCA9555 pins as outputs, driven low, without a high glitch.
// esp_io_expander_set_level() only changes the level of pins which are already outputs, and the component sets the
// output register to 0xFFFF when it is created. Making the pins outputs first would drive them high briefly - which
// would toggle the 9604 power (RB_PWR_ON_IN) or reset it (RB_RESET). So write the output register directly
// (write_output_reg) to set the levels low while the pins are still inputs, then make them outputs
static void expander_outputs_low(uint32_t pins)
{
    uint32_t output = 0;
    ESP_ERROR_CHECK(expander->read_output_reg(expander, &output)); // The component's copy of the output register
    ESP_ERROR_CHECK(expander->write_output_reg(expander, output & ~pins));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, pins, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, pins, 0));
}

// TCA9555: RGB_R, RGB_G, RGB_B, BUZZER, RB_PWR_ON_IN and RB_RESET outputs, driven low. Then RB_ISO output, driven low.
// All other pins inputs
static bool configure_expander(i2c_master_bus_handle_t i2c_bus)
{
    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
        return false;

    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander)); // All pins inputs
    expander_outputs_low(EXP_LED_BUZZER); // RGB LED and buzzer off
    expander_outputs_low(EXP_RB_CONTROL); // Do not toggle the 9604 power, do not reset the 9604
    expander_outputs_low(EXP_RB_ISO);     // Connect the RockBLOCK 9604 signals to the ESP32-S3
    return true;
}

// Library callback: write the 9604 PWR_ON pin. state is the level the 9604 PWR_ON pin should see:
// false = pull PWR_ON low (asserted); true = release PWR_ON.
// On the Shield, driving RB_PWR_ON_IN high turns on a FET on the RockBLOCK which pulls PWR_ON low.
// So RB_PWR_ON_IN is the inverse of state
static void power_on_pin_write(bool state)
{
    esp_io_expander_set_level(expander, EXP_RB_PWR_ON_IN, state ? 0 : 1);
}

// Library callback: write the 9604 RESET pin. state is the level the 9604 RESET_N pin should see:
// false = pull RESET_N low (asserted); true = release RESET_N.
// On the Shield, driving RB_RESET high turns on FET Q5, which pulls the RockBLOCK manual reset (~MR) low.
// So RB_RESET is the inverse of state
static void reset_pin_write(bool state)
{
    esp_io_expander_set_level(expander, EXP_RB_RESET, state ? 0 : 1);
}

// Milliseconds since boot
static uint32_t millis_now(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

// Read one character from the USB Serial/JTAG receive FIFO. Returns -1 if no character is available
static int console_read_char(void)
{
    uint8_t c;
    if (usb_serial_jtag_ll_read_rxfifo(&c, 1) == 1)
        return c;
    return -1;
}

// Send any partial line to the console now
static void console_flush(void)
{
    fflush(stdout);
    fsync(fileno(stdout));
}

// Stop here forever
static void freeze(const char *message)
{
    ESP_LOGE(TAG, "%s", message);
    while (true)
        delay_ms(1000);
}

// Show one line on the e-Paper display (and the console)
static void show_line(const char *line)
{
    ePaper.printf("%s", line);
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
}

// Split a latitude or longitude (degrees * 1e-7) into its sign, whole degrees and decimals.
// Integer printing shows all 7 decimal places exactly, with no floating point rounding
static void split_degrees(int32_t degreesE7, char *sign, unsigned long *whole, unsigned long *decimals)
{
    *sign = (degreesE7 < 0) ? '-' : ' ';
    uint32_t magnitude = (degreesE7 < 0) ? (uint32_t)(-(int64_t)degreesE7) : (uint32_t)degreesE7;
    *whole = magnitude / 10000000UL;
    *decimals = magnitude % 10000000UL;
}

// The names of the fix types and carrier solutions
static const char *fix_name(uint8_t fixType)
{
    static const char *fixNames[] = {"None", "DR", "2D", "3D", "GNSS+DR", "Time"};
    return (fixType <= 5) ? fixNames[fixType] : "?";
}
// The short names of the fix types - for the e-Paper display
static const char *fix_name_short(uint8_t fixType)
{
    static const char *fixNames[] = {"None", "DR", "2D", "3D", "G+DR", "Time"};
    return (fixType <= 5) ? fixNames[fixType] : "?";
}

// Format the horizontal accuracy estimate (mm) in at most 5 characters: "999mm", "99.9m" or ">99m"
static void format_accuracy(uint32_t hAcc, char *buf, size_t len)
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

static const char *carr_name(uint8_t carrSoln)
{
    static const char *carrNames[] = {"None", "Floating", "Fixed"};
    return (carrSoln <= 2) ? carrNames[carrSoln] : "UNKNOWN";
}

// Print the most recent NAV-PVT data to the console and the e-Paper display
static void show_pvt(void)
{
    char latSign, lonSign;
    unsigned long latWhole, latDecimals, lonWhole, lonDecimals;
    split_degrees(pvt.lat, &latSign, &latWhole, &latDecimals);
    split_degrees(pvt.lon, &lonSign, &lonWhole, &lonDecimals);
    char hSign = (pvt.hMSL < 0) ? '-' : ' ';
    uint32_t hMagnitude = (pvt.hMSL < 0) ? (uint32_t)(-(int64_t)pvt.hMSL) : (uint32_t)pvt.hMSL;

    printf("Lat: %c%lu.%07lu  Long: %c%lu.%07lu  Height: %c%lu.%03lu  Fix: %d (%s)  Carrier Solution: %d (%s)  Horizontal Accuracy Estimate: %lu (mm)\n",
           latSign, latWhole, latDecimals, lonSign, lonWhole, lonDecimals,
           hSign, (unsigned long)(hMagnitude / 1000), (unsigned long)(hMagnitude % 1000),
           pvt.fixType, fix_name(pvt.fixType), pvt.carrSoln, carr_name(pvt.carrSoln), (unsigned long)pvt.hAcc);

    // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
    // Each line is also echoed to the console
    ePaper.printf("Lat %c%lu.%07lu", latSign, latWhole, latDecimals);
    ePaper.printf("Lon %c%lu.%07lu", lonSign, lonWhole, lonDecimals);
    ePaper.printf("hMSL %c%lu.%03lu", hSign, (unsigned long)(hMagnitude / 1000), (unsigned long)(hMagnitude % 1000));
    char accuracy[8];
    format_accuracy(pvt.hAcc, accuracy, sizeof(accuracy));
    if ((pvt.carrSoln == 1) || (pvt.carrSoln == 2)) // RTK Float or Fixed
        ePaper.printf("%s %s %s", fix_name_short(pvt.fixType), (pvt.carrSoln == 1) ? "Float" : "Fixed", accuracy);
    else
        ePaper.printf("%s %s", fix_name_short(pvt.fixType), accuracy);

    // Send the four lines to the display (partial update), then deep sleep
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
}

// Callback: push_gpgga is called (by checkCallbacks) when new GPGGA NMEA data arrives.
// Push the GGA to the caster - with CR LF.
// Note: the GNSS library and the Iridium 9604 library both have a class called nmeaMessage. The Iridium 9604 classes
// are inside namespace SparkFun_Iridium_9604. Use :: to select the GNSS library's (global) classes.
static void push_gpgga(::nmeaCallbackDataCommon_t *theData)
{
    if (connectionOpen)
    {
        ::nmeaMessage *msg = myGNSS.getNmeaMessagePtr(theData);
        const char *sentence = (const char *)(msg->_callbackStorage + ((uint32_t)msg->_callbackReadIndex * msg->_messageLength));
        std::string gga = sentence;
        while ((gga.length() > 0) && ((gga.back() == '\r') || (gga.back() == '\n') || (gga.back() == ' ')))
            gga.pop_back(); // Trim
        gga += "\r\n";
        printf("Pushing GGA to server: %s", gga.c_str());
        myModule.socketWrite(socketNum, gga); // Push our current GGA sentence to the caster
    }
}

// Callback: print_pvt_data is called (by checkCallbacks) when new NAV-PVT data arrives.
// The fields are extracted by name. See the GNSS v4 ubxMessages/ubxNAVPVT.h for the field names.
// Copy the fields, so they can be printed and displayed in the main loop
static void print_pvt_data(ubxCallbackDataCommon_t *theData)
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

// Callback: process_socket_data is called by bufferedPoll when RTCM data arrives from the caster.
// Push it to the GNSS
static void process_socket_data(int socket, const char *theData, int dataLength, SfeIPAddress remoteAddress, int remotePort)
{
    printf("processSocketData: Data received on socket %d. Length is %d", socket, dataLength);
    if (connectionOpen)
    {
        printf(". Pushing it to the GNSS...\n");
        myGNSS.pushRawData((uint8_t *)theData, (size_t)dataLength);
        lastReceivedRTCM_ms = millis_now(); // Update lastReceivedRTCM_ms
    }
    else
        printf("\n");
}

// Callback: process_socket_close is called by bufferedPoll when the socket is closed by the remote (+UUSOCL)
static void process_socket_close(int socket)
{
    printf("processSocketClose: Socket %d closed!\n", socket);
    if (socket == socketNum)
    {
        socketNum = -1;
        connectionOpen = false;
    }
}

static void close_client(volatile int *theSocket, volatile bool *connectionIsOpen)
{
    // Check the socket is actually open, otherwise we'll get an error when we try to close it
    if (*theSocket >= 0)
    {
        myModule.socketClose(*theSocket);
        printf("closeConnection: Connection closed!\n");
    }
    else
        printf("closeConnection: Connection was already closed!\n");

    *theSocket = -1;           // Clear the socket number to indicate it is closed
    *connectionIsOpen = false; // Flag that the connection is closed
}

// Connect to the NTRIP Caster. Return true if the connection is successful
static bool begin_client(volatile int *theSocket, volatile bool *connectionIsOpen)
{
    // Sanity check - return now if the socket is already open (should be impossible, but still...)
    if (*theSocket >= 0)
    {
        printf("beginClient: Socket is already open%s\n", *connectionIsOpen ? " and the connection is open!" : "!");
        return (false);
    }

    printf("beginClient: Opening TCP socket\n");
    *theSocket = myModule.socketOpen(IRIDIUM_9604_TCP);
    if (*theSocket == -1)
    {
        printf("beginClient: socketOpen failed!\n");
        return (false);
    }
    printf("beginClient: Using socket %d\n", *theSocket);

    printf("beginClient: Connecting to %s on port %u\n", casterHost, (unsigned)casterPort);
    if (myModule.socketConnect(*theSocket, casterHost, casterPort) != IRIDIUM_9604_SUCCESS)
    {
        printf("beginClient: socketConnect failed!\n");
        close_client(theSocket, connectionIsOpen);
        return (false);
    }
    printf("beginClient: Connected to %s : %u\n", casterHost, (unsigned)casterPort);
    printf("beginClient: Requesting NTRIP Data from mount point %s\n", mountPoint);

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
        printf("beginClient: Sending credentials (not printed)\n");
        unsigned char encodedCredentials[(sizeof(userCredentials) * 4 / 3) + 8];
        size_t olen = 0;
        mbedtls_base64_encode(encodedCredentials, sizeof(encodedCredentials), &olen, (const unsigned char *)userCredentials, strlen(userCredentials));
        encodedCredentials[olen] = 0;
        snprintf(credentials, CREDENTIALS_BUFFER_SIZE, "Authorization: Basic %s\r\n", (const char *)encodedCredentials);
        memset(userCredentials, 0, sizeof(userCredentials)); // Do not leave the credentials in memory
        memset(encodedCredentials, 0, sizeof(encodedCredentials));
    }

    // Add the encoded credentials to the server request
    strncat(serverRequest, credentials, SERVER_BUFFER_SIZE - strlen(serverRequest) - 1);
    strncat(serverRequest, "\r\n", SERVER_BUFFER_SIZE - strlen(serverRequest) - 1);
    printf("beginClient: serverRequest size: %u of %d bytes available\n", (unsigned)strlen(serverRequest), SERVER_BUFFER_SIZE);

    // Send the server request. (It is not printed: it contains the credentials, base64 encoded - which is not encryption)
    printf("beginClient: Sending server request for mount point %s\n", mountPoint);
    myModule.socketWrite(*theSocket, (const char *)serverRequest);
    memset(serverRequest, 0, SERVER_BUFFER_SIZE); // Do not leave the credentials in memory
    memset(credentials, 0, CREDENTIALS_BUFFER_SIZE);
    delete[] serverRequest;
    delete[] credentials;

    // Wait up to 5 seconds for response. Poll the number of available bytes. Don't use the callback yet
    uint32_t startTime = millis_now();
    int availableLength = 0;
    while (availableLength == 0)
    {
        myModule.socketReadAvailable(*theSocket, &availableLength);
        if (millis_now() - startTime > 5000)
        {
            printf("beginClient: Caster timed out!\n");
            close_client(theSocket, connectionIsOpen);
            return (false);
        }
        delay_ms(100);
    }
    printf("beginClient: server replied with %d bytes\n", availableLength);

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
            printf("beginClient: 200 seen!\n");
            connectionResult = 200;
        }
        if (strstr(response, "401") != NULL) // Look for '401 Unauthorized'
        {
            printf("beginClient: Hey - your credentials look bad! Check your caster username and password.\n");
            connectionResult = 401;
        }

        myModule.socketReadAvailable(*theSocket, &availableLength); // Update availableLength
        printf("beginClient: socket now has %d bytes available\n", availableLength);
    }
    delete[] response;

    if (connectionResult != 200)
    {
        printf("beginClient: Failed to connect to %s\n", casterHost);
        close_client(theSocket, connectionIsOpen);
        return (false);
    }

    printf("beginClient: Connected to: %s\n", casterHost);
    lastReceivedRTCM_ms = millis_now(); // Reset timeout
    *connectionIsOpen = true;
    return (true);
}

// Check the connection.
// Return false if: the connection has dropped, or if we receive no data for MAX_TIME_BEFORE_HANGUP_MS
static bool check_connection(int theSocket, bool connectionIsOpen)
{
    if ((theSocket < 0) || !connectionIsOpen) // Check that the connection is still open
    {
        printf("checkConnection: Connection dropped!\n");
        return (false); // Connection has dropped - return false
    }

    // Timeout if we don't have new data for MAX_TIME_BEFORE_HANGUP_MS
    if ((millis_now() - lastReceivedRTCM_ms) > MAX_TIME_BEFORE_HANGUP_MS)
    {
        printf("checkConnection: RTCM timeout!\n");
        return (false); // Connection has timed out - return false
    }

    return (true);
}

// Has the user pressed a key?
static bool key_pressed(void)
{
    if (console_read_char() >= 0) // Check for a new key press
    {
        delay_ms(100);                     // Wait for any more keystrokes to arrive
        while (console_read_char() >= 0) // Discard them
            ;
        return (true);
    }
    return (false);
}

// Process the GNSS and 9604 data. Print and display the NAV-PVT data
static void process_data(void)
{
    myGNSS.checkUblox();     // Check for the arrival of new GNSS data and process it.
    myGNSS.checkCallbacks(); // Check if any GNSS callbacks are waiting to be processed.

    myModule.bufferedPoll(); // Process the Iridium 9604 URC's. This pushes the incoming RTCM data to the GNSS.

    if (pvtReceived) // Print and display the NAV-PVT data
    {
        pvtReceived = false;
        show_pvt();
    }
}

extern "C" void app_main(void)
{
    // Disable the RockBLOCK supercapacitor charger (RB_~CHG_EN high) until the RockBLOCK signals are configured
    pin_output_high(PIN_RB_CHG_EN);

    // Configure the 9604 UART ("Serial1") on the RockBLOCK pins now, so TXD1 (RB_TXDI) idles high from the start - not
    // low (undriven) while the example waits for the supercapacitors to charge. 8 data bits, no parity, 1 stop bit
    uart_config_t uart_cfg = {};
    uart_cfg.baud_rate = MODULE_BAUD;
    uart_cfg.data_bits = UART_DATA_8_BITS;
    uart_cfg.parity = UART_PARITY_DISABLE;
    uart_cfg.stop_bits = UART_STOP_BITS_1;
    uart_cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_cfg.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_driver_install(MODULE_UART, MODULE_UART_RX_BUFFER_SIZE, 0, 0, NULL, 0)); // RX buffer, no TX buffer
    ESP_ERROR_CHECK(uart_param_config(MODULE_UART, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(MODULE_UART, PIN_SERIAL1_TX, PIN_SERIAL1_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    // The bus switch only passes a high level of about 2.3 - 2.5V: the internal pull-up takes RXD1 to a full 3.3V
    gpio_pullup_en(PIN_SERIAL1_RX);

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // Enable peripheral power - for the e-Paper display and the Qwiic GNSS. This also enables the Qwiic I2C level shifter
    pin_output_high(PIN_VP_EN);

    // Let the power stabilize, and give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example23_9604_GNSS_NTRIP_Caster");

    // Initialize the SPI bus and start the e-Paper display
    spi_bus_config_t spi_cfg = {};
    spi_cfg.mosi_io_num = PIN_SPI_PICO;
    spi_cfg.miso_io_num = PIN_SPI_POCI;
    spi_cfg.sclk_io_num = PIN_SPI_SCLK;
    spi_cfg.quadwp_io_num = -1;
    spi_cfg.quadhd_io_num = -1;
    ESP_ERROR_CHECK(spi_bus_initialize(SHARED_SPI_HOST, &spi_cfg, SPI_DMA_CH_AUTO));

    if (!ePaper.begin(SHARED_SPI_HOST, PIN_EP_CS, PIN_EP_DC, PIN_EP_RES, PIN_EP_BUSY))
    {
        ESP_LOGE(TAG, "e-Paper begin failed. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "e-Paper begin success");

    // Clear the screen with a full update. This also sets the background for the partial updates
    ePaper.clearScreen();
    ePaper.deepSleep();

    // From now on: partial updates, and send all four lines to the display with a single update()
    ePaper.setPartialUpdates(true);
    ePaper.setAutoUpdate(false);

    // TCA9555
    i2c_master_bus_handle_t i2c_bus = create_i2c_bus();
    if (!configure_expander(i2c_bus))
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "TCA9555 configured. RockBLOCK signals connected");

    // Enable the RockBLOCK supercapacitor charger (RB_~CHG_EN low)
    gpio_set_level(PIN_RB_CHG_EN, 0);
    ESP_LOGI(TAG, "RockBLOCK supercapacitor charger enabled");

    // Pass the PWR_ON and RESET pin write callbacks to the library
    myModule.setPowerOnPinWriteCallback(&power_on_pin_write);
    myModule.setResetPinWriteCallback(&reset_pin_write);

    // Give the supercapacitors time to charge. (ePaper.printf also prints the line on the console)
    ePaper.printf("Waiting 10 secs");
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
    delay_ms(CHARGE_WAIT_MS);

    // Turn the 9604 on: pulse PWR_ON (through power_on_pin_write), as in the library's Satellite_Example5_Sleep.
    // The 9604 does not always turn itself on - e.g. after AT+CPWROFF it stays off until PWR_ON is pulsed
    ePaper.printf("Power on 9604");
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
    myModule.modulePowerOn();
    delay_ms(MODULE_START_MS); // Give the 9604 time to start

    ePaper.printf("Begin 9604 comms");
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();

    // Try to begin communication with the 9604 until it responds.
    // If the supercapacitors were not charged when PWR_ON was pulsed, the 9604 may still be off: pulse it again every
    // POWER_ON_RETRY_ATTEMPTS failed attempts
    // myModule.enableDebugging(); // Uncomment this line to enable helpful debug messages on the console
    int attempt = 0;
    while (true)
    {
        attempt++;
        ESP_LOGI(TAG, "Begin attempt %d...", attempt);
        if (myModule.begin(MODULE_UART, MODULE_BAUD))
            break;
        ESP_LOGW(TAG, "No response from the 9604. Retrying...");
        if ((attempt % POWER_ON_RETRY_ATTEMPTS) == 0)
        {
            ESP_LOGI(TAG, "Pulsing PWR_ON again to turn the 9604 on...");
            myModule.modulePowerOn();
            delay_ms(MODULE_START_MS);
        }
        else
            delay_ms(BEGIN_RETRY_MS);
    }
    ESP_LOGI(TAG, "Iridium 9604 connected!");

    // This example needs LTE Cat M1. setRAT does nothing if LTE Cat M1 is already selected.
    // (If the RAT does need to be changed, setRAT reboots the module - which takes a few seconds.)
    if (myModule.setRAT(IRIDIUM_9604_RAT_LTE_CAT_M1) != IRIDIUM_9604_SUCCESS)
        freeze("Unable to select the LTE Cat M1 radio access technology! Freezing...");

    // Wait for the 9604 to register on the network. It has only just been turned on, so this can take a while
    show_line("Waiting for LTE");
    std::string currentOperator = "";
    uint32_t registrationStart = millis_now();
    while (myModule.getOperator(&currentOperator) != IRIDIUM_9604_SUCCESS)
    {
        if (millis_now() - registrationStart > REGISTRATION_TIMEOUT_MS)
            freeze("The Iridium 9604 did not connect to an operator. Check the SIM card and the LTE antenna. Freezing...");
        ESP_LOGI(TAG, "Not yet connected to an operator. Waiting...");
        delay_ms(5000);
    }
    ESP_LOGI(TAG, "Connected to: %s", currentOperator.c_str());
    ePaper.printf("%.18s", currentOperator.c_str());
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();

    // The Iridium 9604 does not support the SARA-R5's AT+UPSD / AT+UPSDA data profiles. Its internal TCP/IP stack uses
    // the PDP (Packet Data Protocol) context set by AT+UDCONF=19 (cid 1 - the default EPS bearer), which the network
    // activates during the LTE attach. Check that PDP context is active - and activate it if it is not
    int pdpCid = 1;
    if (myModule.getDefaultPDPcontext(&pdpCid) != IRIDIUM_9604_SUCCESS)
        ESP_LOGW(TAG, "getDefaultPDPcontext failed. Assuming PDP context 1");
    bool pdpActive = false;
    if ((myModule.getPDPcontextState(pdpCid, &pdpActive) != IRIDIUM_9604_SUCCESS) || !pdpActive)
    {
        ESP_LOGI(TAG, "Activating PDP context %d", pdpCid);
        if (myModule.activatePDPcontext(true, pdpCid) != IRIDIUM_9604_SUCCESS)
            freeze("activatePDPcontext failed! Freezing...");
    }

    // Set a callback to process the socket data. This will push the RTCM data to the GNSS
    myModule.setSocketReadCallbackPlus(&process_socket_data);

    // Set a callback to process the socket close
    myModule.setSocketCloseCallback(&process_socket_close);

    // Connect to the u-blox GNSS on the Qwiic bus (default I2C address 0x42). It shares the I2C bus with the TCA9555
    show_line("Begin GNSS");
    // myGNSS.enableDebugging(); // Uncomment this line to enable helpful GNSS debug messages on the console
    while (myGNSS.begin(i2c_bus) == false)
    {
        ESP_LOGW(TAG, "u-blox GNSS not detected at default I2C address. Please check the Qwiic connection. Retrying...");
        delay_ms(1000);
    }
    ESP_LOGI(TAG, "u-blox GNSS connected");

    myGNSS.setI2COutput(COM_TYPE_UBX | COM_TYPE_NMEA);                // Set the I2C port to output both NMEA and UBX messages
    myGNSS.setI2CInput(COM_TYPE_UBX | COM_TYPE_NMEA | COM_TYPE_RTCM3); // Be sure RTCM3 input is enabled. UBX + RTCM3 is not a valid state.

    myGNSS.setDGNSSConfiguration(SFE_UBLOX_DGNSS_MODE_FIXED); // Set the differential mode - ambiguities are fixed whenever possible

    myGNSS.setNavigationFrequency(1); // Set the navigation rate to 1Hz

    myGNSS.setMainTalkerID(SFE_UBLOX_MAIN_TALKER_ID_GP); // Change the NMEA talker ID to GP

    myGNSS.setNmeaCallbackPtr("GGA", &push_gpgga); // Set up the callback for GPGGA

    myGNSS.setVal8(UBLOX_CFG_MSGOUT_NMEA_ID_GGA_I2C, 10); // Tell the module to output GGA every 10 seconds

    myGNSS.setAutoUBX("NAV", "PVT", true);                    // Enable automatic NAV PVT messages
    myGNSS.setAutoCallbackPtr("NAV", "PVT", &print_pvt_data); // Call print_pvt_data when NAV PVT arrives

    show_line("Connecting NTRIP");

    // Use a 'state machine' to open and close the connection
    enum states
    {
        open_connection,
        check_connection_and_wait_for_keypress,
        close_connection,
        waiting_for_keypress
    };
    states state = open_connection;

    while (true)
    {
        process_data();

        switch (state)
        {
        case open_connection:
            printf("Connecting to the NTRIP caster...\n");
            if (begin_client(&socketNum, &connectionOpen)) // Try to open the connection to the caster
            {
                printf("Connected to the NTRIP caster! Press any key to disconnect...\n");
                state = check_connection_and_wait_for_keypress; // Move on
            }
            else
            {
                printf("Could not connect to the caster. Trying again in 5 seconds.\n");
                for (int i = 0; i < 50; i++) // Keep the GNSS data flowing while we wait
                {
                    process_data();
                    delay_ms(100);
                }
            }
            break;

        case check_connection_and_wait_for_keypress:
            // If the connection has dropped or timed out, or if the user has pressed a key
            if ((check_connection(socketNum, connectionOpen) == false) || (key_pressed()))
                state = close_connection; // Move on
            break;

        case close_connection:
            printf("Closing the connection to the NTRIP caster...\n");
            close_client(&socketNum, &connectionOpen);
            printf("Press any key to reconnect...\n");
            console_flush();
            state = waiting_for_keypress; // Move on
            break;

        case waiting_for_keypress:
            // If the user has pressed a key
            if (key_pressed())
                state = open_connection; // Move on
            break;
        }

        delay_ms(1);
    }
}
