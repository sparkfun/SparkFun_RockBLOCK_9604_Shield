/*
  SparkFun RockBLOCK 9604 Shield - Example07_IO (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the IO connections:
    * The 6-way JST IO connector (J2):
        * pin 1 : 3.3V (3.3V_A - always on)
        * pin 2 : ADC  - ESP32-S3 GPIO14 (read here as a digital input: IO14)
        * pin 3 : IO6  - TCA9555 port expander P06
        * pin 4 : IO7  - TCA9555 port expander P07
        * pin 5 : IO17 - TCA9555 port expander P17
        * pin 6 : GND
    * The GPIO header: ESP32-S3 GPIO47 and GPIO48

  Once per second, it reads all six pins and prints their state - H (digital high) or L (digital low) -
  to the console and to the e-Paper display:

      IO14 : H  IO47 : H
      IO6  : L  IO48 : L
      IO7  : H
      IO17 : L

  Pull-ups: IO6, IO7 and IO17 are held high by the TCA9555 internal 100k pull-ups. GPIO14, GPIO47 and
  GPIO48 have no pull-ups on the Shield, so the ESP32-S3 internal pull-ups are enabled. So every pin
  reads H when nothing is connected, and L when it is connected to GND. To test: connect each pin to
  GND (pin 6 of the JST connector) in turn and check that it changes from H to L.

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. Each second, the four lines are printed with
  ePaper.printf (which scrolls them up into place, and echoes them to the console), then sent to
  the display with a single update.
  The display is cleared with a full update first. All later updates are partial updates.
  The display is placed into deep sleep after each update. The next update wakes it automatically.

  Uses the sparkfun/sparkfun_ssd168x_library and espressif/esp_io_expander_tca95xx_16bit components
  (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"

static const char *TAG = "Example07_IO";

// ESP32-S3 GPIO connections
#define PIN_EXT_CS_1 GPIO_NUM_1  // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2  // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4     // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5   // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6    // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7     // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8   // SDA
#define PIN_I2C_SCL GPIO_NUM_9   // SCL
#define PIN_SD_CS GPIO_NUM_10    // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11 // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12 // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13 // SPI POCI (MISO) - used by the microSD card
#define PIN_EP_CS GPIO_NUM_15    // e-Paper CS# (chip select)

// The pins being tested - ESP32-S3 GPIO
#define PIN_IO14 GPIO_NUM_14 // ADC - 6-way JST IO connector pin 2
#define PIN_IO47 GPIO_NUM_47 // GPIO header
#define PIN_IO48 GPIO_NUM_48 // GPIO header

#define SHARED_SPI_HOST SPI2_HOST // The e-Paper display and microSD card share this SPI bus

// TCA9555 port expander - A2, A1 and A0 are tied to GND
#define TCA9555_ADDRESS 0x20

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
#define EXP_IO6 6     // P06 - 6-way JST IO connector pin 3
#define EXP_IO7 7     // P07 - 6-way JST IO connector pin 4
#define EXP_BUZZER 8  // P10
#define EXP_RGB_B 11  // P13
#define EXP_RGB_R 12  // P14
#define EXP_RGB_G 13  // P15
#define EXP_IO17 15   // P17 - 6-way JST IO connector pin 5
#define EXP_OUTPUTS ((1UL << EXP_BUZZER) | (1UL << EXP_RGB_R) | (1UL << EXP_RGB_G) | (1UL << EXP_RGB_B))
#define EXP_ALL_PINS 0xFFFFUL

#define UPDATE_INTERVAL_MS 1000 // Read, print and update the display once per second

static EPaperText ePaper;
static esp_io_expander_handle_t expander = NULL;

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

static unsigned long millis_now(void)
{
    return (unsigned long)(esp_timer_get_time() / 1000ULL);
}

// Configure a GPIO as an output and drive it high
static void pin_output_high(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_level(pin, 1);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);
}

// Configure a GPIO as an input with the internal pull-up enabled
static void pin_input_pullup(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin, GPIO_PULLUP_ONLY);
}

// TCA9555: RGB_R, RGB_G, RGB_B and BUZZER outputs, driven low. All other pins (including IO6, IO7 and IO17) inputs
static bool configure_expander(void)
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

    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
        return false;

    // Creating the handle resets the expander registers to their defaults:
    // all pins are inputs and the Output Port registers are 0xFFFF
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_ALL_PINS & ~EXP_OUTPUTS, IO_EXPANDER_INPUT));
    // The component only allows the level to be set on output pins,
    // so the buzzer may click and the LED flash briefly here
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_OUTPUTS, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_OUTPUTS, 0));
    return true;
}

static char level_char(bool high)
{
    return high ? 'H' : 'L';
}

extern "C" void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example07_IO");

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // The pins being tested: inputs with the internal pull-ups enabled (there are no pull-ups on the Shield)
    pin_input_pullup(PIN_IO14);
    pin_input_pullup(PIN_IO47);
    pin_input_pullup(PIN_IO48);

    // Enable peripheral power - the e-Paper display is powered by 3.3V_P
    pin_output_high(PIN_VP_EN);
    delay_ms(100); // Let the power stabilize

    if (!configure_expander())
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "TCA9555 configured");

    // Initialize the shared SPI bus
    spi_bus_config_t spi_cfg = {};
    spi_cfg.mosi_io_num = PIN_SPI_PICO;
    spi_cfg.miso_io_num = PIN_SPI_POCI;
    spi_cfg.sclk_io_num = PIN_SPI_SCLK;
    spi_cfg.quadwp_io_num = -1;
    spi_cfg.quadhd_io_num = -1;
    spi_cfg.max_transfer_sz = 0; // Use the default
    ESP_ERROR_CHECK(spi_bus_initialize(SHARED_SPI_HOST, &spi_cfg, SPI_DMA_CH_AUTO));

    // Start the e-Paper display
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

    while (1)
    {
        unsigned long start_time = millis_now();

        // Read the pins
        bool io14 = (gpio_get_level(PIN_IO14) == 1);
        bool io47 = (gpio_get_level(PIN_IO47) == 1);
        bool io48 = (gpio_get_level(PIN_IO48) == 1);

        uint32_t inputs = 0;
        if (esp_io_expander_get_level(expander, EXP_ALL_PINS, &inputs) != ESP_OK)
        {
            ESP_LOGW(TAG, "TCA9555 read failed");
            delay_ms(UPDATE_INTERVAL_MS);
            continue;
        }
        bool io6 = (inputs & (1UL << EXP_IO6)) != 0;
        bool io7 = (inputs & (1UL << EXP_IO7)) != 0;
        bool io17 = (inputs & (1UL << EXP_IO17)) != 0;

        // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
        // Each line is also echoed to the console
        ePaper.printf("IO14 : %c  IO47 : %c", level_char(io14), level_char(io47));
        ePaper.printf("IO6  : %c  IO48 : %c", level_char(io6), level_char(io48));
        ePaper.printf("IO7  : %c", level_char(io7));
        ePaper.printf("IO17 : %c", level_char(io17));
        printf("\n");

        // Send the four lines to the display (partial update), then deep sleep
        if (!ePaper.update())
            ESP_LOGW(TAG, "Display update timed out");
        ePaper.deepSleep();

        // Once per second
        unsigned long elapsed = millis_now() - start_time;
        if (elapsed < UPDATE_INTERVAL_MS)
            delay_ms(UPDATE_INTERVAL_MS - elapsed);
    }
}
