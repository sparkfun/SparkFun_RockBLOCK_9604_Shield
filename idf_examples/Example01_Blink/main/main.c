/*
  SparkFun RockBLOCK 9604 Shield - Example01_Blink (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example:
    * Drives EXT_CS_1 and EXT_CS_2 high (deselects any external SPI devices)
    * Drives VP_EN low (disables the 3.3V_P peripheral power zone)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G and RGB_B are outputs
      and all other expander pins are inputs
    * Cycles the RGB LED through Off-Red-Green-Blue-Yellow-Magenta-Cyan-White,
      dwelling on each color for 1 second, forever

  The RGB LED (D1) is common-cathode. Each anode is driven directly by a TCA9555 pin through
  a current-limiting resistor. Drive the pin high to illuminate that color.
  The TCA9555 and the LED are powered by the always-on 3.3V_A rail, so the LED works with
  peripheral power (VP_EN) disabled.

  Uses the espressif/esp_io_expander_tca95xx_16bit component (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdbool.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

static const char *TAG = "Example01_Blink";

// ESP32-S3 GPIO connections
#define PIN_EXT_CS_1 GPIO_NUM_1 // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2 // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4    // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
#define PIN_I2C_SDA GPIO_NUM_8  // SDA
#define PIN_I2C_SCL GPIO_NUM_9  // SCL

// TCA9555 port expander - A2, A1 and A0 are tied to GND
#define TCA9555_ADDRESS 0x20

// TCA9555 pin masks: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_RGB_ALL (EXP_RGB_R | EXP_RGB_G | EXP_RGB_B)
#define EXP_ALL_PINS 0xFFFFUL

typedef struct
{
    const char *name;
    bool red;
    bool green;
    bool blue;
} rgb_color_t;

static const rgb_color_t colors[] = {
    {"Off", false, false, false},
    {"Red", true, false, false},
    {"Green", false, true, false},
    {"Blue", false, false, true},
    {"Yellow", true, true, false},
    {"Magenta", true, false, true},
    {"Cyan", false, true, true},
    {"White", true, true, true},
};
#define NUM_COLORS (sizeof(colors) / sizeof(colors[0]))

static esp_err_t set_rgb(esp_io_expander_handle_t expander, bool red, bool green, bool blue)
{
    uint32_t on_mask = (red ? EXP_RGB_R : 0) | (green ? EXP_RGB_G : 0) | (blue ? EXP_RGB_B : 0);
    uint32_t off_mask = EXP_RGB_ALL & ~on_mask;
    esp_err_t err = ESP_OK;
    if (off_mask)
        err = esp_io_expander_set_level(expander, off_mask, 0);
    if ((err == ESP_OK) && on_mask)
        err = esp_io_expander_set_level(expander, on_mask, 1);
    return err;
}

void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example01_Blink");

    // Deselect the external SPI devices and disable peripheral power.
    // Set the output levels first so the pins don't glitch when they become outputs.
    gpio_set_level(PIN_EXT_CS_1, 1);
    gpio_set_level(PIN_EXT_CS_2, 1);
    gpio_set_level(PIN_VP_EN, 0);
    const gpio_config_t gpio_cfg = {
        .pin_bit_mask = (1ULL << PIN_EXT_CS_1) | (1ULL << PIN_EXT_CS_2) | (1ULL << PIN_VP_EN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    ESP_ERROR_CHECK(gpio_config(&gpio_cfg));
    ESP_ERROR_CHECK(gpio_set_level(PIN_EXT_CS_1, 1));
    ESP_ERROR_CHECK(gpio_set_level(PIN_EXT_CS_2, 1));
    ESP_ERROR_CHECK(gpio_set_level(PIN_VP_EN, 0));

    // I2C bus
    const i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // The Shield has 2.2k pull-ups too (JP5)
    };
    i2c_master_bus_handle_t i2c_bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &i2c_bus));

    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            vTaskDelay(pdMS_TO_TICKS(1000));
    }
    ESP_LOGI(TAG, "TCA9555 detected");

    // TCA9555. Creating the handle resets the expander registers to their defaults:
    // all pins are inputs and the Output Port registers are 0xFFFF
    esp_io_expander_handle_t expander = NULL;
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));

    // Leave all other expander pins set to input
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_ALL_PINS & ~EXP_RGB_ALL, IO_EXPANDER_INPUT));

    // RGB pins as outputs. The esp_io_expander component only allows the level to be set on
    // output pins, so the LED may flash white for a few hundred microseconds here
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_RGB_ALL, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(set_rgb(expander, false, false, false));

    while (1)
    {
        for (size_t i = 0; i < NUM_COLORS; i++)
        {
            ESP_LOGI(TAG, "%s", colors[i].name);
            esp_err_t err = set_rgb(expander, colors[i].red, colors[i].green, colors[i].blue);
            if (err != ESP_OK)
                ESP_LOGW(TAG, "set_rgb failed: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(1000));
        }
    }
}
