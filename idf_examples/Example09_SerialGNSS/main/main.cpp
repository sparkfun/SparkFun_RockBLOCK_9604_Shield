/*
  SparkFun RockBLOCK 9604 Shield - Example09_SerialGNSS (ESP-IDF)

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
  console and to the e-Paper display, in this form:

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

  Uses the sparkfun/sparkfun_u-blox_gnss_v4, sparkfun/sparkfun_ssd168x_library and
  espressif/esp_io_expander_tca95xx_16bit components (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_u-blox_GNSS_v4.h"
#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"

static const char *TAG = "Example09_SerialGNSS";

#define PIN_EXT_CS_1 GPIO_NUM_1  // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2  // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4     // VP_EN       : High enables 3.3V_P - the e-Paper display (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5   // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6    // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7     // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8   // SDA - main I2C bus (TCA9555)
#define PIN_I2C_SCL GPIO_NUM_9   // SCL - main I2C bus (TCA9555)
#define PIN_SD_CS GPIO_NUM_10    // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11 // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12 // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13 // SPI POCI (MISO)
#define PIN_EP_CS GPIO_NUM_15    // e-Paper CS# (chip select)
#define PIN_SERIAL1_TX GPIO_NUM_43 // TXD0 - 4-way JST connector (J12) pin 2 - to GNSS RX
#define PIN_SERIAL1_RX GPIO_NUM_44 // RXD0 - 4-way JST connector (J12) pin 3 - to GNSS TX

#define GNSS_UART UART_NUM_1 // "Serial1"
#define GNSS_BAUD 38400      // GNSS UART1 baud rate. u-blox X20, F9 and M10 modules default to 38400 baud. Change this if required
#define GNSS_UART_RX_BUFFER_SIZE 2048 // The e-Paper update blocks the loop for a while: a large buffer holds the GNSS data until it can be read

#define SHARED_SPI_HOST SPI2_HOST

#define TCA9555_ADDRESS 0x20

#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8 // P10
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_OUTPUTS ((uint32_t)(EXP_BUZZER | EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))
#define EXP_ALL_PINS 0xFFFFUL

static SFE_UBLOX_GNSS_SERIAL myGNSS; // SFE_UBLOX_GNSS_SERIAL uses Serial (UART)

static EPaperText ePaper;

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

static void pin_output_high(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_level(pin, 1);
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

// TCA9555: RGB_R, RGB_G, RGB_B and BUZZER outputs, driven low. All other pins inputs
static bool configure_expander(i2c_master_bus_handle_t i2c_bus)
{
    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
        return false;

    esp_io_expander_handle_t expander = NULL;
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_ALL_PINS & ~EXP_OUTPUTS, IO_EXPANDER_INPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_OUTPUTS, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_OUTPUTS, 0));
    return true;
}

// Split a NAV-PVT latitude or longitude (degrees * 10^-7) into sign, whole degrees and 8 decimal places
static void split_degrees(int32_t degreesE7, char *sign, unsigned long *whole, unsigned long *decimals)
{
    *sign = (degreesE7 < 0) ? '-' : ' ';
    uint32_t magnitude = (degreesE7 < 0) ? (uint32_t)(-(int64_t)degreesE7) : (uint32_t)degreesE7;
    *whole = magnitude / 10000000UL;
    *decimals = (magnitude % 10000000UL) * 10UL; // 7 decimal places of data, shown as 8
}

extern "C" void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example09_SerialGNSS");

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // Enable peripheral power - for the e-Paper display. (The GNSS is powered from J12 pin 1: 3.3V_A, which powers the ESP32-S3 too)
    pin_output_high(PIN_VP_EN);
    delay_ms(100); // Let the power stabilize

    i2c_master_bus_handle_t i2c_bus = create_i2c_bus();

    if (!configure_expander(i2c_bus))
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "TCA9555 configured");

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

    // Configure the GNSS UART ("Serial1") on the J12 pins: 8 data bits, no parity, 1 stop bit
    uart_config_t uart_cfg = {};
    uart_cfg.baud_rate = GNSS_BAUD;
    uart_cfg.data_bits = UART_DATA_8_BITS;
    uart_cfg.parity = UART_PARITY_DISABLE;
    uart_cfg.stop_bits = UART_STOP_BITS_1;
    uart_cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_cfg.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_driver_install(GNSS_UART, GNSS_UART_RX_BUFFER_SIZE, 0, 0, NULL, 0)); // RX buffer, no TX buffer
    ESP_ERROR_CHECK(uart_param_config(GNSS_UART, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(GNSS_UART, PIN_SERIAL1_TX, PIN_SERIAL1_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    // Connect to the u-blox GNSS on the UART
    // myGNSS.enableDebugging(); // Uncomment this line to enable helpful debug messages on the console
    while (myGNSS.begin(GNSS_UART) == false)
    {
        ESP_LOGW(TAG, "u-blox GNSS not detected on UART1. Please check the baud rate and the TX / RX connections. Retrying...");
        delay_ms(1000);
    }
    ESP_LOGI(TAG, "u-blox GNSS connected");

    // Turn off NMEA on the GNSS UART1 - only output UBX. VAL_LAYER_RAM: the change is lost when the GNSS is powered off
    myGNSS.setUART1Output(COM_TYPE_UBX, VAL_LAYER_RAM);

    // Enable periodic ("automatic") NAV-PVT messages on the GNSS UART1
    myGNSS.setAutoUBX("NAV", "PVT");

    while (true)
    {
        // Because we called setAutoUBX("NAV", "PVT"), the library knows NAV-PVT messages will be arriving periodically.
        // getNAVPVT() does not poll. It returns true (once) when a fresh NAV-PVT message has arrived.
        // To ensure we are reading fresh data, read the NAV-PVT fields within the `if (getNAVPVT())`:
        if (myGNSS.getNAVPVT())
        {
            char latSign, lonSign;
            unsigned long latWhole, latDecimals, lonWhole, lonDecimals;
            split_degrees(myGNSS.getLatitude(), &latSign, &latWhole, &latDecimals);
            split_degrees(myGNSS.getLongitude(), &lonSign, &lonWhole, &lonDecimals);

            int32_t altitudeMM = myGNSS.getAltitudeMSL(); // Height above mean sea level in mm
            char altSign = (altitudeMM < 0) ? '-' : ' ';
            uint32_t altMagnitude = (altitudeMM < 0) ? (uint32_t)(-(int64_t)altitudeMM) : (uint32_t)altitudeMM;

            // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
            // Each line is also echoed to the console
            ePaper.printf("%02u:%02u:%02u %02u/%02u/%02u", (unsigned)myGNSS.getHour(), (unsigned)myGNSS.getMinute(),
                          (unsigned)myGNSS.getSecond(), (unsigned)(myGNSS.getYear() % 100), (unsigned)myGNSS.getMonth(),
                          (unsigned)myGNSS.getDay());
            ePaper.printf("Lat %c%lu.%08lu", latSign, latWhole, latDecimals);
            ePaper.printf("Lon %c%lu.%08lu", lonSign, lonWhole, lonDecimals);
            ePaper.printf("Alt %c%lu.%03lu", altSign, (unsigned long)(altMagnitude / 1000), (unsigned long)(altMagnitude % 1000));
            printf("\n");

            // Send the four lines to the display (partial update), then deep sleep
            if (!ePaper.update())
                ESP_LOGW(TAG, "Display update timed out");
            ePaper.deepSleep();
        }

        delay_ms(50);
    }
}
