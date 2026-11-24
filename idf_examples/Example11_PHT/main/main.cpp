/*
  SparkFun RockBLOCK 9604 Shield - Example11_PHT (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the MS8607 Pressure, Humidity and Temperature (PHT) sensor (U1).

  The MS8607 is on the main I2C bus (SDA GPIO8, SCL GPIO9), with the TCA9555 port expander.
  It is two sensors in one package, at two I2C addresses:
    * 0x76 : pressure and temperature
    * 0x40 : humidity
  It is powered from the 3.3V_A rail, so it is always powered when the ESP32-S3 is.

  There is no MS8607 component in the ESP Component Registry, so this example includes simple functions
  to configure and read the sensor over I2C: see ms8607.h and ms8607.c.
    * ms8607_init() resets both sensors, reads and checks the pressure sensor calibration (PROM),
      and configures the humidity sensor: 12-bit resolution, heater off
    * ms8607_read() measures the pressure, temperature and humidity

  Once per second, the pressure, humidity and temperature are printed to the console and to the
  e-Paper display, in this form:

      P: PPPP.PPP mbar
      H: HH %RH
      T: sTT.T degC

  where 's' is the sign: '' (nothing) or '-'. The values are not zero-padded.
  Note: the MS8607 pressure resolution is 0.01 mbar, so the third decimal place is always 0.
  The humidity is rounded to the nearest whole %RH, and limited to 0 - 100 %RH.

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. The three lines are printed at the top of the
  display; the fourth line is blank. The display is cleared with a full update first. All later updates
  are partial updates. The display is placed into deep sleep between updates.

  Uses the sparkfun/sparkfun_ssd168x_library and espressif/esp_io_expander_tca95xx_16bit components
  (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"
#include "ms8607.h"

static const char *TAG = "Example11_PHT";

#define PIN_EXT_CS_1 GPIO_NUM_1  // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2  // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4     // VP_EN       : High enables 3.3V_P - the e-Paper display (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5   // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6    // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7     // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8   // SDA - main I2C bus (TCA9555, MS8607)
#define PIN_I2C_SCL GPIO_NUM_9   // SCL - main I2C bus (TCA9555, MS8607)
#define PIN_SD_CS GPIO_NUM_10    // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11 // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12 // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13 // SPI POCI (MISO)
#define PIN_EP_CS GPIO_NUM_15    // e-Paper CS# (chip select)

#define SHARED_SPI_HOST SPI2_HOST

#define TCA9555_ADDRESS 0x20

#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8 // P10
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_OUTPUTS ((uint32_t)(EXP_BUZZER | EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))
#define EXP_ALL_PINS 0xFFFFUL

#define READ_INTERVAL_MS 1000 // Read the sensor and update the display once per second

static ms8607_t pht; // The MS8607 PHT sensor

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

static void pin_output_high(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_level(pin, 1);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);
}

// Create the I2C master bus (shared by the TCA9555 and the MS8607)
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

extern "C" void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example11_PHT");

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // Enable peripheral power - for the e-Paper display. (The MS8607 is powered from 3.3V_A)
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

    // Start the MS8607: reset, read the pressure calibration, configure the humidity sensor
    esp_err_t err = ms8607_init(i2c_bus, &pht);
    if (err != ESP_OK)
    {
        ESP_LOGE(TAG, "MS8607 init failed: %s. Please check the I2C connections. Freezing...", esp_err_to_name(err));
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "MS8607 configured");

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

    unsigned long last_read_time = millis_now() - READ_INTERVAL_MS; // Read straight away

    while (true)
    {
        if ((millis_now() - last_read_time) < READ_INTERVAL_MS)
        {
            delay_ms(10);
            continue;
        }
        last_read_time += READ_INTERVAL_MS;
        if ((millis_now() - last_read_time) >= READ_INTERVAL_MS) // If we have fallen behind, start again from now
            last_read_time = millis_now();

        // Read the pressure (mbar), temperature (degC) and humidity (%RH)
        float pressure, temperature, humidity;
        err = ms8607_read(&pht, &pressure, &temperature, &humidity);
        if (err != ESP_OK)
        {
            ESP_LOGW(TAG, "MS8607 read failed: %s", esp_err_to_name(err));
            continue; // Try again in one second
        }

        // Humidity: rounded to the nearest whole %RH, limited to 0 - 100 %RH
        long humidity_rounded = lroundf(humidity);
        if (humidity_rounded < 0)
            humidity_rounded = 0;
        if (humidity_rounded > 100)
            humidity_rounded = 100;

        // Temperature: rounded to 0.1 degC. Printed as sign ('' or '-'), whole degrees and tenths,
        // so that small negative values print as "0.0", not "-0.0"
        long tenths = lroundf(temperature * 10.0f);
        const char *temp_sign = (tenths < 0) ? "-" : "";
        unsigned long tenths_magnitude = (unsigned long)labs(tenths);

        // Print the lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
        // Each line is also echoed to the console. The fourth line is blank - it separates the readings
        // on the console
        ePaper.printf("P: %.3f mbar", pressure);
        ePaper.printf("H: %ld %%RH", humidity_rounded);
        ePaper.printf("T: %s%lu.%lu degC", temp_sign, tenths_magnitude / 10, tenths_magnitude % 10);
        ePaper.printf("%s", "");

        // Send the four lines to the display (partial update), then deep sleep
        if (!ePaper.update())
            ESP_LOGW(TAG, "Display update timed out");
        ePaper.deepSleep();
    }
}
