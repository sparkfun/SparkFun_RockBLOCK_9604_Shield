/*
  SparkFun RockBLOCK 9604 Shield - Example03_e-Paper (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example:
    * Drives EXT_CS_1 and EXT_CS_2 high (deselects the external SPI devices)
    * Drives SD_CS high (deselects the microSD card, which shares the SPI bus)
    * Drives VP_EN high (enables the 3.3V_P peripheral power zone - which powers the e-Paper display)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G, RGB_B and BUZZER are outputs
      (all driven low) and all other expander pins are inputs
    * Displays four lines of "Lorem ipsum" placeholder text on the e-Paper display, using the 10x20 font
    * Places the e-Paper display into deep sleep

  The GoodDisplay GDEM0097T61 0.97" (184x88 pixels, SSD1680) e-Paper display is used in its rotated
  (landscape) orientation. The text utilities are in EPaperText.h:
    * The text is held in a simple 2D char array: four lines of up to 18 characters
    * ePaper.printf() scrolls the bottom three lines up by one (erasing the top line),
      then prints to the bottom line
    * ePaper.clearScreen() does a quick erase of the four lines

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

static const char *TAG = "Example03_e-Paper";

// ESP32-S3 GPIO connections
#define PIN_EXT_CS_1 GPIO_NUM_1 // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2 // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4    // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5  // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6   // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7    // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8  // SDA
#define PIN_I2C_SCL GPIO_NUM_9  // SCL
#define PIN_SD_CS GPIO_NUM_10   // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11 // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12 // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13 // SPI POCI (MISO) - used by the microSD card
#define PIN_EP_CS GPIO_NUM_15   // e-Paper CS# (chip select)

#define EPAPER_SPI_HOST SPI2_HOST

// TCA9555 port expander - A2, A1 and A0 are tied to GND
#define TCA9555_ADDRESS 0x20

// TCA9555 pin masks: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8 // P10
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_OUTPUTS ((uint32_t)(EXP_BUZZER | EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))
#define EXP_ALL_PINS 0xFFFFUL

static EPaperText ePaper;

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

// TCA9555: RGB_R, RGB_G, RGB_B and BUZZER outputs, driven low. All other pins inputs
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
    esp_io_expander_handle_t expander = NULL;
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_ALL_PINS & ~EXP_OUTPUTS, IO_EXPANDER_INPUT));
    // The component only allows the level to be set on output pins,
    // so the buzzer may click and the LED flash briefly here
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_OUTPUTS, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_OUTPUTS, 0));
    return true;
}

extern "C" void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example03_e-Paper");

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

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

    // Initialize the SPI bus. (It is shared with the microSD card)
    spi_bus_config_t spi_cfg = {};
    spi_cfg.mosi_io_num = PIN_SPI_PICO;
    spi_cfg.miso_io_num = PIN_SPI_POCI;
    spi_cfg.sclk_io_num = PIN_SPI_SCLK;
    spi_cfg.quadwp_io_num = -1;
    spi_cfg.quadhd_io_num = -1;
    spi_cfg.max_transfer_sz = 0; // Use the default
    ESP_ERROR_CHECK(spi_bus_initialize(EPAPER_SPI_HOST, &spi_cfg, SPI_DMA_CH_AUTO));

    // Start the e-Paper display. begin() performs a full update which clears the display
    if (!ePaper.begin(EPAPER_SPI_HOST, PIN_EP_CS, PIN_EP_DC, PIN_EP_RES, PIN_EP_BUSY))
    {
        ESP_LOGE(TAG, "e-Paper begin failed. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "e-Paper begin success");

    // Print all four lines, then send them to the display with a single (full) update.
    // Each printf scrolls the lines up by one, so the first line printed ends up at the top
    ePaper.setAutoUpdate(false);
    ePaper.printf("Lorem ipsum dolor");
    ePaper.printf("sit amet, consec-");
    ePaper.printf("tetur adipiscing");
    ePaper.printf("elit, sed do...");

    unsigned long start_time = millis_now();
    if (ePaper.update())
        ESP_LOGI(TAG, "Display update took %lums", millis_now() - start_time);
    else
        ESP_LOGW(TAG, "Display update timed out");

    // Place the display into deep sleep. The text stays on the display with no power
    ePaper.deepSleep();
    ESP_LOGI(TAG, "e-Paper display is in deep sleep");

    while (1)
        delay_ms(1000);
}
