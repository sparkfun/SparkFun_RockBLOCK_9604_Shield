/*
  SparkFun RockBLOCK 9604 Shield - Example21_9604_Satellite_SBD_WiFi_Gateway (ESP-IDF)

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
    * Runs a DNS server (every name points to the Shield) and a web server (esp_http_server), so the web page opens
      as a captive portal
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

  Uses the sparkfun/sparkfun_iridium_9604_library, sparkfun/sparkfun_ssd168x_library and
  espressif/esp_io_expander_tca95xx_16bit components (see main/idf_component.yml).
  sdkconfig.defaults enables WebSocket support (CONFIG_HTTPD_WS_SUPPORT) and a single large app partition.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <atomic>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_netif.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "nvs_flash.h"
#include "lwip/sockets.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_Iridium_9604.h"
#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"
#include "SbdPortal.h"
#include "web_assets.h"

// ESP-IDF v6 does not call the WebSocket URI handler for the handshake: the new connection is handled by the
// post-handshake callback (ws_post_handshake below). sdkconfig.defaults enables it. If you see this error, delete
// sdkconfig (it was created before the option was added to sdkconfig.defaults) and build again
#ifndef CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT
#error "Please enable CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT: delete sdkconfig and build again"
#endif

static const char *TAG = "SBD_WiFi_Gateway";

#define PIN_EXT_CS_1 GPIO_NUM_1    // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2    // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4       // VP_EN       : High enables 3.3V_P - the e-Paper display (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5     // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6      // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7       // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8     // SDA - main I2C bus (TCA9555)
#define PIN_I2C_SCL GPIO_NUM_9     // SCL - main I2C bus (TCA9555)
#define PIN_SD_CS GPIO_NUM_10      // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11   // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12   // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13   // SPI POCI (MISO)
#define PIN_EP_CS GPIO_NUM_15      // e-Paper CS# (chip select)
#define PIN_SERIAL1_TX GPIO_NUM_17 // TXD1 - to the RockBLOCK TXDI (via U2)
#define PIN_SERIAL1_RX GPIO_NUM_18 // RXD1 - from the RockBLOCK RXDO (via U16)
#define PIN_RB_CHG_EN GPIO_NUM_21  // RB_~CHG_EN  : RockBLOCK supercapacitor charger enable - active low. High disables the charger

// The 9604 (as Example20_9604_NMEA_RMC)
#define MODULE_UART UART_NUM_1          // "Serial1"
#define MODULE_BAUD 115200              // The 9604 defaults to 115200 baud
#define MODULE_UART_RX_BUFFER_SIZE 4096 // The e-Paper update blocks the loop for a while: a large buffer holds the 9604 data
#define CHARGE_WAIT_MS 10000            // Wait for the supercapacitors to charge before the first begin attempt
#define MODULE_START_MS 5000            // After modulePowerOn(), give the 9604 this long to start
#define BEGIN_RETRY_MS 1000             // If a begin attempt fails, wait this long before the next
#define POWER_ON_RETRY_ATTEMPTS 10      // After this many failed begin attempts, pulse PWR_ON again
#define SERIAL_NUMBER_RETRY_MS 2000     // If the serial number / IMEI read fails, wait this long before the next

#define SHARED_SPI_HOST SPI2_HOST

#define TCA9555_ADDRESS 0x20

#define EXP_NAV_CENTER IO_EXPANDER_PIN_NUM_2    // P02 - Nav Switch CENTER (low when pressed). Hold at start-up: new WiFi password
#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8        // P10
#define EXP_RB_PWR_ON_IN IO_EXPANDER_PIN_NUM_9  // P11 - RockBLOCK On/Off input. Driving it high toggles the 9604 power
#define EXP_RB_RESET IO_EXPANDER_PIN_NUM_10     // P12 - RockBLOCK manual reset FET gate. Driving it high resets the 9604
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11        // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12        // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13        // P15
#define EXP_RB_ISO IO_EXPANDER_PIN_NUM_14       // P16 - ~OE of the RockBLOCK signal switches. Low connects the 9604 signals
#define EXP_LED_BUZZER ((uint32_t)(EXP_BUZZER | EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))
#define EXP_RB_CONTROL ((uint32_t)(EXP_RB_PWR_ON_IN | EXP_RB_RESET))

// WiFi Access Point
#define AP_IP_STRING "192.168.4.1" // The default ESP-IDF Access Point address
#define AP_URL "http://192.168.4.1/"
#define AP_CHANNEL 1
#define AP_MAX_STATIONS 4
#define DNS_PORT 53

// The 9604. No power or reset pin (-1): the pin write callbacks are used instead. maxInitTries is 0: each begin() is a
// single, quick attempt (see Example20_9604_NMEA_RMC)
static SFE_IRIDIUM_9604 myModule(-1, -1, 0);

static EPaperText ePaper;

static esp_io_expander_handle_t expander = NULL; // The TCA9555

static httpd_handle_t httpServer = NULL;

static SbdPortal::Portal portal; // The shared state, the connections and the command queue (see SbdPortal.h)

// The most recent RMC fields, copied by rmc_callback()
static struct
{
    char time[16]; // hhmmss.ss (UTC)
    char date[8];  // ddmmyy (UTC)
    char lat[16];  // Latitude in degrees (the library converts ddmm.mmmmm to degrees). Empty if no fix
    char NS[2];    // N or S
    char lon[16];  // Longitude in degrees. Empty if no fix
    char EW[2];    // E or W
} rmc;
static bool rmcReceived = false;

// The SBD receive (MT) buffer and its length. They must stay valid until the SBD callback fires: they are global
static uint8_t mtBuffer[SbdPortal::MT_MAX_LENGTH];
static size_t mtLength = 0;
static bool sbdSessionRunning = false;
static bool nmeaRestorePending = false; // The NMEA RMC messages are turned off during each SBD session: turn them back on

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

// Configure TCA9555 pins as outputs, driven low, without a high glitch (see Example20_9604_NMEA_RMC):
// write the output register directly to set the levels low while the pins are still inputs, then make them outputs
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

// Is the Nav Switch CENTER button pressed? (Low when pressed)
static bool center_pressed(void)
{
    uint32_t levels = 0;
    if (esp_io_expander_get_level(expander, EXP_NAV_CENTER, &levels) != ESP_OK)
        return false;
    return (levels & EXP_NAV_CENTER) == 0;
}

// Library callback: write the 9604 PWR_ON pin. state is the level the 9604 PWR_ON pin should see:
// false = pull PWR_ON low (asserted); true = release PWR_ON.
// On the Shield, driving RB_PWR_ON_IN high turns on a FET on the RockBLOCK which pulls PWR_ON low
static void power_on_pin_write(bool state)
{
    esp_io_expander_set_level(expander, EXP_RB_PWR_ON_IN, state ? 0 : 1);
}

// Library callback: write the 9604 RESET pin. state is the level the 9604 RESET_N pin should see.
// On the Shield, driving RB_RESET high turns on FET Q5, which pulls the RockBLOCK manual reset (~MR) low
static void reset_pin_write(bool state)
{
    esp_io_expander_set_level(expander, EXP_RB_RESET, state ? 0 : 1);
}

// Show a progress line on the e-Paper display (and the console)
static void show_progress(const char *text)
{
    ePaper.printf("%s", text);
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
}

// Callback: rmc_callback is called by bufferedPoll (via checkCallbacks) when a new RMC message has arrived.
// Copy the fields. The main loop passes them to the web page
static void rmc_callback(SparkFun_Iridium_9604::nmeaCallbackDataCommon_t *theData)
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
static std::string sbd_result_text(IRIDIUM_9604_error_t status, const IRIDIUM_9604_sbd_session_t *session)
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
static void sbd_callback(IRIDIUM_9604_error_t status, const IRIDIUM_9604_sbd_session_t *session)
{
    sbdSessionRunning = false;
    nmeaRestorePending = true; // The main loop turns the NMEA RMC messages back on
    std::string text = sbd_result_text(status, session);
    ESP_LOGI(TAG, "SBD session complete: %s", text.c_str());

    bool received = (session != nullptr) && (session->mtStatus == 1) && (mtLength > 0) &&
                    ((status == IRIDIUM_9604_SUCCESS) || (status == IRIDIUM_9604_ERROR_SBD_RX_OVERFLOW));
    if (received)
    {
        std::string mt;
        bool isHex;
        SbdPortal::formatMT(mtBuffer, mtLength, mt, isHex);
        ESP_LOGI(TAG, "MT message received: %u bytes (%s): %s", (unsigned)mtLength, isHex ? "ASCII-encoded hex" : "text",
                 mt.c_str());
    }
    int waiting = myModule.getWaitingMessageCount();
    ESP_LOGI(TAG, "Messages waiting at the gateway: %d", waiting);
    portal.setSessionResult(text, waiting, received ? mtBuffer : nullptr, mtLength);
}

// Start an SBD session for a command from the web page. The session runs in the background: sbd_callback is called
// when it is complete. An empty message (CMD_CHECK) is a mailbox check: the library clears the MO buffer first
static void start_sbd_session(const SbdPortal::Command &cmd)
{
    mtLength = sizeof(mtBuffer); // In: the buffer size. The library sets it to the number of bytes received
    const char *message = (cmd.type == SbdPortal::CMD_SEND) ? cmd.msg : nullptr;

    // A message of only pairs of HEX digits ("0"-"9", "A"-"F") is sent as binary (see SbdPortal::hexToBinary)
    static uint8_t binary[SbdPortal::MO_MAX_LENGTH];
    size_t binaryLength = 0;
    bool isBinary = SbdPortal::hexToBinary(message, binary, sizeof(binary), binaryLength);
    if (message == nullptr)
        ESP_LOGI(TAG, "Starting an SBD session (check for messages)");
    else if (isBinary)
        ESP_LOGI(TAG, "Starting an SBD session (send %u bytes as binary, and receive)", (unsigned)binaryLength);
    else
        ESP_LOGI(TAG, "Starting an SBD session (send %u characters as text, and receive)", (unsigned)strlen(message));

    // Turn off the NMEA messages (URCs) during the session. The callback asks the main loop to turn them back on
    if (myModule.disableAllNMEA() != IRIDIUM_9604_SUCCESS)
        ESP_LOGW(TAG, "Unable to turn off the NMEA messages. Continuing anyway...");

    IRIDIUM_9604_error_t err = isBinary ? myModule.sendReceiveSBDBinary(binary, binaryLength, mtBuffer, &mtLength)
                                        : myModule.sendReceiveSBDText(message, mtBuffer, &mtLength);
    if (err == IRIDIUM_9604_SUCCESS)
        sbdSessionRunning = true;
    else
    {
        char buf[96];
        snprintf(buf, sizeof(buf), "Failed - the SBD session could not be started (error %d)", (int)err);
        ESP_LOGW(TAG, "SBD session complete: %s", buf);
        nmeaRestorePending = true;
        portal.setSessionResult(std::string(buf), myModule.getWaitingMessageCount(), nullptr, 0);
    }
}

// ------------------------------------------------------------------------------------------------
// DNS server: answers every query with the Access Point address, so every name leads to the portal

static void dns_server_task(void *arg)
{
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0)
    {
        ESP_LOGE(TAG, "DNS server: socket failed");
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in addr = {};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(DNS_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0)
    {
        ESP_LOGE(TAG, "DNS server: bind failed");
        close(sock);
        vTaskDelete(NULL);
        return;
    }

    const uint32_t apIp = inet_addr(AP_IP_STRING); // Network byte order
    uint8_t buf[512];
    while (true)
    {
        struct sockaddr_in from;
        socklen_t fromLen = sizeof(from);
        int len = recvfrom(sock, buf, sizeof(buf), 0, (struct sockaddr *)&from, &fromLen);
        if (len < 12)
            continue; // Too short for a DNS header
        if ((buf[2] & 0xF8) != 0x00) // QR = 0 (query) and OPCODE = 0 (standard query) only
            continue;
        if (((buf[4] << 8) | buf[5]) < 1) // QDCOUNT
            continue;

        // Find the end of the first question: QNAME (labels), QTYPE, QCLASS
        int i = 12;
        bool valid = true;
        while ((i < len) && (buf[i] != 0))
        {
            if ((buf[i] & 0xC0) != 0) // Compression is not expected in a question
            {
                valid = false;
                break;
            }
            i += buf[i] + 1;
        }
        int questionEnd = i + 5; // The zero length byte, QTYPE (2), QCLASS (2)
        if (!valid || (questionEnd > len) || (questionEnd + 16 > (int)sizeof(buf)))
            continue;
        uint16_t qtype = (buf[i + 1] << 8) | buf[i + 2];

        // The reply: the header and the first question, plus an A record for an A (or ANY) query
        bool answer = (qtype == 1) || (qtype == 255);
        buf[2] = 0x84 | (buf[2] & 0x01); // QR = 1, AA = 1, keep RD
        buf[3] = 0x00;                   // RA = 0, RCODE = 0 (no error)
        buf[4] = 0;
        buf[5] = 1;                      // QDCOUNT = 1
        buf[6] = 0;
        buf[7] = answer ? 1 : 0;         // ANCOUNT
        buf[8] = buf[9] = buf[10] = buf[11] = 0;
        int n = questionEnd;
        if (answer)
        {
            const uint8_t record[12] = {0xC0, 0x0C,             // Name: pointer to the question name
                                        0x00, 0x01, 0x00, 0x01, // Type A, class IN
                                        0x00, 0x00, 0x00, 0x3C, // TTL 60 seconds
                                        0x00, 0x04};            // RDLENGTH 4
            memcpy(&buf[n], record, sizeof(record));
            n += sizeof(record);
            memcpy(&buf[n], &apIp, 4);
            n += 4;
        }
        sendto(sock, buf, n, 0, (struct sockaddr *)&from, fromLen);
    }
}

// ------------------------------------------------------------------------------------------------
// Web server

// Add the security headers to a response.
// Content-Security-Policy: only the page's own files, and the WebSocket on the Access Point
static void add_security_headers(httpd_req_t *req)
{
    httpd_resp_set_hdr(req, "Content-Security-Policy",
                       "default-src 'self'; connect-src 'self' ws://192.168.4.1; img-src 'self'; "
                       "object-src 'none'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'");
    httpd_resp_set_hdr(req, "X-Content-Type-Options", "nosniff");
    httpd_resp_set_hdr(req, "Referrer-Policy", "no-referrer");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
}

// Redirect to the portal page. Used for every unknown URL - including the operating system connectivity checks
// (e.g. Android /generate_204, Apple /hotspot-detect.html, Windows /connecttest.txt) - so the portal opens automatically
static esp_err_t redirect_to_portal(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", AP_URL);
    add_security_headers(req);
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t not_found_handler(httpd_req_t *req, httpd_err_code_t err)
{
    (void)err;
    return redirect_to_portal(req);
}

// Serve one of the embedded (gzip-compressed) web page files
static esp_err_t asset_handler(httpd_req_t *req)
{
    // Requests for any other host name (e.g. a connectivity check) go to the portal - so the page always comes
    // from 192.168.4.1, which the Content-Security-Policy and the WebSocket expect
    char host[32];
    if ((httpd_req_get_hdr_value_str(req, "Host", host, sizeof(host)) != ESP_OK) || (strcmp(host, AP_IP_STRING) != 0))
        return redirect_to_portal(req);

    const WebAssets::Asset *asset = (const WebAssets::Asset *)req->user_ctx;
    httpd_resp_set_type(req, asset->contentType);
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    add_security_headers(req);
    return httpd_resp_send(req, (const char *)asset->data, asset->length);
}

// Send a text message on a WebSocket, from inside a handler
static void ws_send_text(httpd_req_t *req, const std::string &text)
{
    httpd_ws_frame_t frame = {};
    frame.final = true;
    frame.type = HTTPD_WS_TYPE_TEXT;
    frame.payload = (uint8_t *)text.data();
    frame.len = text.size();
    httpd_ws_send_frame(req, &frame);
}

// A new WebSocket connection: the handshake is complete. Called by the HTTP server task (ws_post_handshake_cb).
// Sends this page its role ('write' or read only) and the current state. The connection's socket number is its ID
static esp_err_t ws_post_handshake(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);
    std::string hello;
    if (!portal.onOpen((uint32_t)fd, hello))
    {
        ESP_LOGW(TAG, "Web page rejected: too many connections");
        ws_send_text(req, "{\"t\":\"full\"}");
        httpd_sess_trigger_close(req->handle, fd);
        return ESP_OK;
    }
    bool canWrite = (hello.find("\"write\":true") != std::string::npos);
    ESP_LOGI(TAG, "Web page connected (socket %d): %s", fd, canWrite ? "'write' privileges" : "read only");
    ws_send_text(req, hello);
    ws_send_text(req, portal.stateJson());
    return ESP_OK;
}

// The WebSocket handler: a message from a web page. Called by the HTTP server task, not the main loop: SbdPortal.h
// protects the shared state with a mutex, and only queues the commands. The 9604 is only ever used from the main loop
static esp_err_t ws_handler(httpd_req_t *req)
{
    int fd = httpd_req_to_sockfd(req);

    if (req->method == HTTP_GET) // Not called for the handshake by ESP-IDF v6 (see ws_post_handshake)
        return ESP_OK;

    // A message from the web page. Read the frame length first
    httpd_ws_frame_t frame = {};
    esp_err_t err = httpd_ws_recv_frame(req, &frame, 0);
    if (err != ESP_OK)
        return err;
    if ((frame.type != HTTPD_WS_TYPE_TEXT) || !frame.final || (frame.len > SbdPortal::MAX_WS_FRAME))
    {
        // Only single-frame text messages, up to MAX_WS_FRAME bytes, are accepted. Close the connection: the rest of
        // the frame has not been read
        ws_send_text(req, "{\"t\":\"reject\",\"msg\":\"Invalid command\"}");
        httpd_sess_trigger_close(req->handle, fd);
        return ESP_OK;
    }

    uint8_t payload[SbdPortal::MAX_WS_FRAME + 1];
    frame.payload = payload;
    err = httpd_ws_recv_frame(req, &frame, frame.len);
    if (err != ESP_OK)
        return err;

    std::string reject;
    if (!portal.onMessage((uint32_t)fd, (const char *)payload, frame.len, reject))
        ws_send_text(req, reject);
    // Accepted commands are carried out by the main loop. The new state is sent to all of the pages from there
    return ESP_OK;
}

// Called when any HTTP or WebSocket connection closes
static void on_close(httpd_handle_t hd, int sockfd)
{
    (void)hd;
    if (portal.onClose((uint32_t)sockfd)) // true if it was a web page (WebSocket) connection
        ESP_LOGI(TAG, "Web page disconnected (socket %d)", sockfd);
    close(sockfd);
}

// Send a text message to every open WebSocket connection - as one work item, queued on the HTTP server task
// (httpd_queue_work). The server's work queue is small (CONFIG_LWIP_UDP_RECVMBOX_SIZE, 6 by default), so one item
// per update - not one per connection
struct WsAsyncMessage
{
    size_t len;
    char data[1]; // len bytes follow
};

// The number of updates queued and not yet sent. If a connection stops responding (e.g. a phone goes out of range),
// each send to it can block the server task for send_wait_timeout. The state is sent every second: without this
// limit the work queue fills up and the server stops responding. (It also leaves room in the queue for the server's
// own work, e.g. closing connections)
static std::atomic<int> pendingSends(0);
#define MAX_PENDING_SENDS 2

static void ws_async_send_all(void *arg)
{
    WsAsyncMessage *msg = (WsAsyncMessage *)arg;
    uint32_t ids[SbdPortal::MAX_CONNECTIONS];
    int n = portal.connectionIds(ids);
    for (int i = 0; i < n; i++)
    {
        int fd = (int)ids[i];
        if (httpd_ws_get_fd_info(httpServer, fd) != HTTPD_WS_CLIENT_WEBSOCKET)
            continue;
        httpd_ws_frame_t frame = {};
        frame.final = true;
        frame.type = HTTPD_WS_TYPE_TEXT;
        frame.payload = (uint8_t *)msg->data;
        frame.len = msg->len;
        if (httpd_ws_send_frame_async(httpServer, fd, &frame) != ESP_OK)
            httpd_sess_trigger_close(httpServer, fd); // The connection is not responding: close it
    }
    free(msg);
    pendingSends--;
}

static void ws_send_all(const std::string &text)
{
    if (pendingSends >= MAX_PENDING_SENDS)
        return; // The server task is behind: skip this update (the state is sent again when it next changes)
    WsAsyncMessage *msg = (WsAsyncMessage *)malloc(sizeof(WsAsyncMessage) + text.size());
    if (msg == nullptr)
        return;
    msg->len = text.size();
    memcpy(msg->data, text.data(), text.size());
    pendingSends++;
    if (httpd_queue_work(httpServer, ws_async_send_all, msg) != ESP_OK)
    {
        free(msg);
        pendingSends--;
    }
}

// Close all of the web server connections from one IP address. Called when a station leaves the Access Point: its
// connections would otherwise stay open (and keep the 'write' privileges) until TCP gives up, minutes later
static void close_connections_from(uint32_t ip)
{
    if ((httpServer == NULL) || (ip == 0))
        return;
    int fds[16];
    size_t n = sizeof(fds) / sizeof(fds[0]);
    if (httpd_get_client_list(httpServer, &n, fds) != ESP_OK)
        return;
    for (size_t i = 0; i < n; i++)
    {
        struct sockaddr_storage addr = {};
        socklen_t len = sizeof(addr);
        if (getpeername(fds[i], (struct sockaddr *)&addr, &len) != 0)
            continue;
        uint32_t peer = 0;
        if (addr.ss_family == AF_INET)
            peer = ((struct sockaddr_in *)&addr)->sin_addr.s_addr;
        else if (addr.ss_family == AF_INET6) // The server socket is dual stack: IPv4-mapped IPv6 (::ffff:a.b.c.d)
            memcpy(&peer, &((struct sockaddr_in6 *)&addr)->sin6_addr.s6_addr[12], sizeof(peer));
        if (peer == ip)
            httpd_sess_trigger_close(httpServer, fds[i]);
    }
}

static void start_web_server(void)
{
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.max_open_sockets = 12; // Up to 8 WebSockets (SbdPortal::MAX_CONNECTIONS), plus the page requests
    config.max_uri_handlers = WebAssets::NUM_ASSETS + 1;
    config.lru_purge_enable = true;
    config.stack_size = 8192;
    config.close_fn = on_close;
    config.send_wait_timeout = 2; // Seconds. A connection which is not responding blocks the server for at most this
    ESP_ERROR_CHECK(httpd_start(&httpServer, &config));

    for (size_t i = 0; i < WebAssets::NUM_ASSETS; i++)
    {
        httpd_uri_t uri = {};
        uri.uri = WebAssets::ASSETS[i].path;
        uri.method = HTTP_GET;
        uri.handler = asset_handler;
        uri.user_ctx = (void *)&WebAssets::ASSETS[i];
        httpd_register_uri_handler(httpServer, &uri);
    }

    httpd_uri_t ws = {};
    ws.uri = "/ws";
    ws.method = HTTP_GET;
    ws.handler = ws_handler;
    ws.is_websocket = true;
    ws.ws_post_handshake_cb = ws_post_handshake; // A new connection (ESP-IDF v6 does not call ws_handler for it)
    httpd_register_uri_handler(httpServer, &ws);

    httpd_register_err_handler(httpServer, HTTPD_404_NOT_FOUND, not_found_handler);

    // The captive portal checks (e.g. Windows /connecttest.txt, every 30 seconds) are redirected by
    // not_found_handler, but esp_http_server logs a 'not found' warning for each one first. Connections reset by the
    // phone or computer are logged as warnings too. Only log errors from these two
    esp_log_level_set("httpd_uri", ESP_LOG_ERROR);
    esp_log_level_set("httpd_txrx", ESP_LOG_ERROR);
}

// ------------------------------------------------------------------------------------------------
// WiFi Access Point

// The IP address the DHCP server gave each station, so its web page connections can be closed when it leaves.
// Kept in RAM only. (The station MAC and IP addresses are not logged: they are personal data)
static struct
{
    uint8_t mac[6];
    uint32_t ip;
} stationIps[AP_MAX_STATIONS * 2];

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if ((base == IP_EVENT) && (id == IP_EVENT_ASSIGNED_IP_TO_CLIENT))
    {
        const ip_event_assigned_ip_to_client_t *e = (const ip_event_assigned_ip_to_client_t *)data;
        int slot = 0;
        for (int i = 0; i < (int)(sizeof(stationIps) / sizeof(stationIps[0])); i++)
        {
            if (memcmp(stationIps[i].mac, e->mac, 6) == 0)
            {
                slot = i; // This station again
                break;
            }
            if (stationIps[i].ip == 0)
                slot = i; // A free slot
        }
        memcpy(stationIps[slot].mac, e->mac, 6);
        stationIps[slot].ip = e->ip.addr;
    }
    else if ((base == WIFI_EVENT) && (id == WIFI_EVENT_AP_STACONNECTED))
        ESP_LOGI(TAG, "A station has connected to the Access Point");
    else if ((base == WIFI_EVENT) && (id == WIFI_EVENT_AP_STADISCONNECTED))
    {
        ESP_LOGI(TAG, "A station has disconnected from the Access Point");
        // Close its web page connections now: this frees the 'write' privileges if it had them
        const wifi_event_ap_stadisconnected_t *e = (const wifi_event_ap_stadisconnected_t *)data;
        for (int i = 0; i < (int)(sizeof(stationIps) / sizeof(stationIps[0])); i++)
        {
            if ((stationIps[i].ip != 0) && (memcmp(stationIps[i].mac, e->mac, 6) == 0))
            {
                close_connections_from(stationIps[i].ip);
                memset(&stationIps[i], 0, sizeof(stationIps[i]));
            }
        }
    }
}

static void start_access_point(const char *ssid, const char *password)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_t *apNetif = esp_netif_create_default_wifi_ap(); // 192.168.4.1, with a DHCP server

    // Make the DHCP server offer the Access Point as the DNS server, so every name leads to the portal
    esp_netif_dns_info_t dns = {};
    dns.ip.type = ESP_IPADDR_TYPE_V4;
    dns.ip.u_addr.ip4.addr = inet_addr(AP_IP_STRING);
    uint8_t offerDns = 0x02; // OFFER_DNS
    esp_netif_dhcps_stop(apNetif);
    esp_netif_dhcps_option(apNetif, ESP_NETIF_OP_SET, ESP_NETIF_DOMAIN_NAME_SERVER, &offerDns, sizeof(offerDns));
    esp_netif_set_dns_info(apNetif, ESP_NETIF_DNS_MAIN, &dns);
    esp_netif_dhcps_start(apNetif);

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init));
    ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM)); // Do not store the WiFi configuration in flash
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_ASSIGNED_IP_TO_CLIENT, &wifi_event_handler, NULL));

    wifi_config_t config = {};
    strlcpy((char *)config.ap.ssid, ssid, sizeof(config.ap.ssid));
    config.ap.ssid_len = strlen(ssid);
    strlcpy((char *)config.ap.password, password, sizeof(config.ap.password));
    config.ap.channel = AP_CHANNEL;
    config.ap.max_connection = AP_MAX_STATIONS;
    config.ap.authmode = WIFI_AUTH_WPA2_WPA3_PSK; // WPA2-PSK and WPA3-SAE
    config.ap.pmf_cfg.required = false;           // WPA2 devices do not need PMF. WPA3 devices use it
    config.ap.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP)); // Access Point only: no station mode
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &config));
    ESP_ERROR_CHECK(esp_wifi_start());
    memset(&config, 0, sizeof(config));
    ESP_LOGI(TAG, "WiFi Access Point started: WPA2 / WPA3. SSID: %s  IP: %s", ssid, AP_IP_STRING);
}

// ------------------------------------------------------------------------------------------------

extern "C" void app_main(void)
{
    // ---- Start the 9604: exactly as Example20_9604_NMEA_RMC

    // Disable the RockBLOCK supercapacitor charger (RB_~CHG_EN high) until the RockBLOCK signals are configured
    pin_output_high(PIN_RB_CHG_EN);

    // Configure the 9604 UART now, so TXD1 (RB_TXDI) idles high from the start
    uart_config_t uart_cfg = {};
    uart_cfg.baud_rate = MODULE_BAUD;
    uart_cfg.data_bits = UART_DATA_8_BITS;
    uart_cfg.parity = UART_PARITY_DISABLE;
    uart_cfg.stop_bits = UART_STOP_BITS_1;
    uart_cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_cfg.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_driver_install(MODULE_UART, MODULE_UART_RX_BUFFER_SIZE, 0, 0, NULL, 0));
    ESP_ERROR_CHECK(uart_param_config(MODULE_UART, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(MODULE_UART, PIN_SERIAL1_TX, PIN_SERIAL1_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    gpio_pullup_en(PIN_SERIAL1_RX); // The bus switch only passes about 2.3 - 2.5V: pull RXD1 up to 3.3V

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // Enable peripheral power - for the e-Paper display
    pin_output_high(PIN_VP_EN);

    // Let the power stabilize, and give the native USB serial port time to (re)connect
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example21_9604_Satellite_SBD_WiFi_Gateway");

    // NVS: needed by WiFi, and to store the WiFi password
    esp_err_t err = nvs_flash_init();
    if ((err == ESP_ERR_NVS_NO_FREE_PAGES) || (err == ESP_ERR_NVS_NEW_VERSION_FOUND))
    {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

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
    ePaper.clearScreen(); // Full update. This also sets the background for the partial updates
    ePaper.deepSleep();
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

    // Factory reset: is the Nav Switch CENTER button being held down? (It is checked again before the password is read)
    bool newPassword = center_pressed();

    // Enable the RockBLOCK supercapacitor charger (RB_~CHG_EN low)
    gpio_set_level(PIN_RB_CHG_EN, 0);
    ESP_LOGI(TAG, "RockBLOCK supercapacitor charger enabled");

    // Pass the PWR_ON and RESET pin write callbacks to the library
    myModule.setPowerOnPinWriteCallback(&power_on_pin_write);
    myModule.setResetPinWriteCallback(&reset_pin_write);

    // Give the supercapacitors time to charge
    show_progress("Waiting 10 secs");
    delay_ms(CHARGE_WAIT_MS);

    // Turn the 9604 on: pulse PWR_ON, as in the library's Satellite_Example5_Sleep
    show_progress("Power on 9604");
    myModule.modulePowerOn();
    delay_ms(MODULE_START_MS);

    show_progress("Begin 9604 comms");

    // Try to begin communication with the 9604 until it responds. Pulse PWR_ON again every POWER_ON_RETRY_ATTEMPTS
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

    // ---- Satellite, GNSS and the serial number

    // SBD needs the satellite RAT. setRAT does nothing if the satellite RAT is already selected.
    // (If the RAT does need to be changed, setRAT reboots the module - which takes a few seconds)
    while (myModule.setRAT(IRIDIUM_9604_RAT_SATELLITE) != IRIDIUM_9604_SUCCESS)
    {
        ESP_LOGW(TAG, "Unable to select the satellite RAT. Retrying...");
        delay_ms(5000);
    }
    ESP_LOGI(TAG, "Satellite RAT selected");

    // Turn the GNSS on, enable the RMC message as a URC, and register the RMC callback (as Example20)
    if (myModule.gpsPower(true) != IRIDIUM_9604_SUCCESS)
        ESP_LOGW(TAG, "gpsPower failed! Continuing anyway...");
    if (myModule.setNMEAoutput("RMC", 1, IRIDIUM_9604_NMEA_OUTPUT_URC) != IRIDIUM_9604_SUCCESS)
        ESP_LOGW(TAG, "setNMEAoutput failed!");
    myModule.setNmeaCallbackPtr("RMC", &rmc_callback);

    // Read the satellite serial number and IMEI. Keep retrying: the Access Point is never started without them
    std::string serialNumber, imei;
    while (true)
    {
        if ((myModule.getSatelliteSerialNumber(&serialNumber, &imei) == IRIDIUM_9604_SUCCESS) &&
            (serialNumber.size() > 0) && (imei.size() == 15))
            break;
        ESP_LOGW(TAG, "Unable to read the satellite serial number and IMEI. Retrying...");
        delay_ms(SERIAL_NUMBER_RETRY_MS);
    }
    std::string ssid = "RB9604_" + serialNumber;
    ESP_LOGI(TAG, "Satellite serial number: %s", serialNumber.c_str());

    // ---- The WiFi password

    newPassword = newPassword || center_pressed();
    if (newPassword)
        ESP_LOGI(TAG, "Nav Switch CENTER is held down: generating a new WiFi password (factory reset)");
    char password[SbdPortal::PASSWORD_LENGTH + 1];
    bool generated = false;
    if (!SbdPortal::loadOrCreatePassword(imei.c_str(), newPassword, password, &generated))
    {
        ESP_LOGE(TAG, "Unable to read or store the WiFi password (NVS). Freezing...");
        while (1)
            delay_ms(1000);
    }
    // Do not print the password to the console: it is only shown on the e-Paper display
    ESP_LOGI(TAG, "%s", generated ? "A new WiFi password has been generated and stored" : "WiFi password read from NVS");

    // ---- The WiFi Access Point

    if (!portal.begin(ssid.c_str()))
    {
        ESP_LOGE(TAG, "Out of memory. Freezing...");
        while (1)
            delay_ms(1000);
    }
    start_access_point(ssid.c_str(), password);

    // Show the SSID and password on the e-Paper display. Echo is turned off, so the password is not printed
    ePaper.setEcho(false);
    ePaper.printf("SSID:");
    ePaper.printf("%s", ssid.c_str());
    ePaper.printf("Password:");
    ePaper.printf("%s", password);
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
    memset(password, 0, sizeof(password));

    // ---- The captive portal: DNS server, web server and WebSocket

    xTaskCreate(dns_server_task, "dns_server", 4096, NULL, 5, NULL);
    start_web_server();

    // The SBD sessions run in the background: sbd_callback is called when each one is complete
    myModule.setSBDCallback(&sbd_callback);

    ESP_LOGI(TAG, "Ready. Connect to the WiFi Access Point: the web page opens automatically (or browse to http://192.168.4.1/)");

    while (true)
    {
        myModule.bufferedPoll(); // Process the URCs: calls rmc_callback, and sbd_callback when an SBD session is complete

        // Pass the latest RMC data to the web pages
        if (rmcReceived)
        {
            static bool firstRMC = true;
            if (firstRMC)
            {
                firstRMC = false;
                ESP_LOGI(TAG, "RMC messages are being received from the 9604"); // (The position is not printed)
            }
            rmcReceived = false;
            portal.setRMC(rmc.time, rmc.date, rmc.lat, rmc.NS, rmc.lon, rmc.EW);
        }

        // Turn the NMEA RMC messages back on when the SBD session is complete (they are off during the session)
        if (nmeaRestorePending && !sbdSessionRunning)
        {
            nmeaRestorePending = false;
            if (myModule.setNMEAoutput("RMC", 1, IRIDIUM_9604_NMEA_OUTPUT_URC) != IRIDIUM_9604_SUCCESS)
                ESP_LOGW(TAG, "Unable to turn the NMEA RMC messages back on");
        }

        // Start an SBD session for a command from the web page. (The web page connection was checked by SbdPortal)
        SbdPortal::Command cmd;
        if (!sbdSessionRunning && portal.nextCommand(cmd))
            start_sbd_session(cmd);

        // Send the state to every page when it has changed
        if (portal.takeChanged())
            ws_send_all(portal.stateJson());

        delay_ms(10);
    }
}
