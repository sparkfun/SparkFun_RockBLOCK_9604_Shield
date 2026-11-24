/*
  SparkFun RockBLOCK 9604 Shield - Example02_Beep (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example:
    * Drives EXT_CS_1 and EXT_CS_2 high (deselects any external SPI devices)
    * Drives VP_EN high (enables the 3.3V_P peripheral power zone)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G, RGB_B and BUZZER are outputs
      (all driven low initially) and all other expander pins are inputs
    * Bit-bangs the BUZZER pin over I2C to play a three note Doh-Ray-Me tune:
      0.5 seconds per note, followed by 3.5 seconds of silence. The 5 second cycle repeats forever

  The buzzer (BZ1) is a passive (magnetic) buzzer with no internal oscillator. It needs to be
  driven with a square wave at the frequency of the note. It is powered by the 3.3V_P peripheral
  rail, so VP_EN must be high. The low side of the buzzer is switched by an AO3404A N-channel
  MOSFET (Q2). The TCA9555 BUZZER pin drives the MOSFET gate.

  How the square wave is generated:
    * Each edge is one call to esp_io_expander_set_level. The esp_io_expander_tca95xx_16bit
      component caches the direction and output registers, so each call is a single I2C write
      of the two Output Port registers
    * The edges are scheduled using esp_timer_get_time(). The code waits until each edge is due
      before writing it. So the pitch is set by the schedule, not by the I2C write time - provided
      each write takes less than half a period
    * The I2C write time is measured at startup and the achieved frequency of every note is logged
    * If a write finishes after the next edge was due, the edge is counted as "late" and the
      schedule is re-synchronised. Lots of late edges mean the note is too high to bit-bang

  Uses the espressif/esp_io_expander_tca95xx_16bit component (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdbool.h>
#include <inttypes.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

static const char *TAG = "Example02_Beep";

// ESP32-S3 GPIO connections
#define PIN_EXT_CS_1 GPIO_NUM_1 // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2 // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4    // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
#define PIN_I2C_SDA GPIO_NUM_8  // SDA
#define PIN_I2C_SCL GPIO_NUM_9  // SCL

// TCA9555 port expander - A2, A1 and A0 are tied to GND
#define TCA9555_ADDRESS 0x20

// TCA9555 pin masks: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8 // P10
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_OUTPUTS (EXP_BUZZER | EXP_RGB_R | EXP_RGB_G | EXP_RGB_B)
#define EXP_ALL_PINS 0xFFFFUL

// The tune. C6, D6 and E6 are louder than C5-E5 on small magnetic buzzers.
// For a lower tune, use 523.25, 587.33 and 659.26 Hz (C5, D5, E5)
typedef struct
{
    const char *name;
    float frequency_hz;
} tune_note_t;

static const tune_note_t tune[] = {
    {"Doh (C6)", 1046.50f},
    {"Ray (D6)", 1174.66f},
    {"Me  (E6)", 1318.51f},
};
#define NUM_NOTES (sizeof(tune) / sizeof(tune[0]))

#define NOTE_MS 500    // Duration of each note
#define CYCLE_MS 5000  // The whole cycle: 3 x 0.5 seconds of tune + 3.5 seconds of silence
#define DEBUG_TIMING 1 // Log the timing of every note (during the silence)

// Timing results for one note - logged after the tune, so the logging doesn't disturb the timing
typedef struct
{
    int64_t half_period_us;
    float achieved_hz;
    uint32_t edges;
    uint32_t late_edges;
    uint32_t write_errors;
    int64_t avg_write_us;
    int64_t max_write_us;
} note_stats_t;

static note_stats_t stats[NUM_NOTES];

// Play one note by bit-banging the BUZZER pin for duration_ms
static void play_note(esp_io_expander_handle_t expander, const tune_note_t *note, uint32_t duration_ms, note_stats_t *s)
{
    const int64_t half_period_us = (int64_t)((500000.0f / note->frequency_hz) + 0.5f);
    const int64_t duration_us = (int64_t)duration_ms * 1000;

    uint32_t edges = 0;
    uint32_t late_edges = 0;
    uint32_t write_errors = 0;
    int64_t total_write_us = 0;
    int64_t max_write_us = 0;
    uint32_t level = 0;

    const int64_t start_us = esp_timer_get_time();
    int64_t next_edge_us = start_us;

    while ((esp_timer_get_time() - start_us) < duration_us)
    {
        // Wait until the next edge is due
        while (esp_timer_get_time() < next_edge_us)
            ;

        level ^= 1;
        int64_t write_start_us = esp_timer_get_time();
        if (esp_io_expander_set_level(expander, EXP_BUZZER, level) != ESP_OK)
            write_errors++;
        int64_t write_us = esp_timer_get_time() - write_start_us;

        edges++;
        total_write_us += write_us;
        if (write_us > max_write_us)
            max_write_us = write_us;

        next_edge_us += half_period_us;
        if (esp_timer_get_time() > next_edge_us) // Did we miss the next edge?
        {
            late_edges++;
            next_edge_us = esp_timer_get_time(); // Re-synchronise rather than trying to catch up
        }
    }
    const int64_t elapsed_us = esp_timer_get_time() - start_us;

    // Always finish with the buzzer off - don't leave DC flowing through the coil
    esp_io_expander_set_level(expander, EXP_BUZZER, 0);

    s->half_period_us = half_period_us;
    s->achieved_hz = (edges / 2.0f) / (elapsed_us / 1000000.0f);
    s->edges = edges;
    s->late_edges = late_edges;
    s->write_errors = write_errors;
    s->avg_write_us = edges ? total_write_us / edges : 0;
    s->max_write_us = max_write_us;
}

// Measure the time taken by a single Output Port write
static void measure_write_timing(esp_io_expander_handle_t expander)
{
    const int num_writes = 200;
    int64_t max_us = 0;
    int64_t start_us = esp_timer_get_time();
    for (int i = 0; i < num_writes; i++)
    {
        int64_t t0 = esp_timer_get_time();
        esp_io_expander_set_level(expander, EXP_BUZZER, 0);
        int64_t dt = esp_timer_get_time() - t0;
        if (dt > max_us)
            max_us = dt;
    }
    int64_t avg_us = (esp_timer_get_time() - start_us) / num_writes;
    ESP_LOGI(TAG, "Output Port write time avg %" PRId64 " us, max %" PRId64 " us", avg_us, max_us);
    ESP_LOGI(TAG, "Highest note that can be bit-banged reliably is approx. %" PRId64 " Hz",
             500000 / (max_us ? max_us : 1));
}

void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example02_Beep");

    // Deselect the external SPI devices and enable peripheral power.
    // Set the output levels first so the pins don't glitch when they become outputs.
    gpio_set_level(PIN_EXT_CS_1, 1);
    gpio_set_level(PIN_EXT_CS_2, 1);
    gpio_set_level(PIN_VP_EN, 1);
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
    ESP_ERROR_CHECK(gpio_set_level(PIN_VP_EN, 1));
    vTaskDelay(pdMS_TO_TICKS(10)); // Let the 3.3V_P regulator start up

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
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_ALL_PINS & ~EXP_OUTPUTS, IO_EXPANDER_INPUT));

    // BUZZER and RGB as outputs, driven low. The esp_io_expander component only allows the level
    // to be set on output pins, so the buzzer may click and the LED flash briefly here
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_OUTPUTS, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_OUTPUTS, 0));

    measure_write_timing(expander);

    while (1)
    {
        int64_t cycle_start_us = esp_timer_get_time();

        for (size_t i = 0; i < NUM_NOTES; i++)
            play_note(expander, &tune[i], NOTE_MS, &stats[i]);

#if DEBUG_TIMING
        for (size_t i = 0; i < NUM_NOTES; i++)
        {
            ESP_LOGI(TAG, "%s : target %7.2f Hz (half period %4" PRId64 " us) : achieved %7.2f Hz : %4" PRIu32 " edges : "
                          "I2C write avg %3" PRId64 " us, max %3" PRId64 " us : %" PRIu32 " late : %" PRIu32 " errors",
                     tune[i].name, tune[i].frequency_hz, stats[i].half_period_us, stats[i].achieved_hz,
                     stats[i].edges, stats[i].avg_write_us, stats[i].max_write_us,
                     stats[i].late_edges, stats[i].write_errors);
        }
#endif

        // Silence for the rest of the 5 second cycle
        int64_t elapsed_ms = (esp_timer_get_time() - cycle_start_us) / 1000;
        if (elapsed_ms < CYCLE_MS)
            vTaskDelay(pdMS_TO_TICKS(CYCLE_MS - elapsed_ms));
    }
}
