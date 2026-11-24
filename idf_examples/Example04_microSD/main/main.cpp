/*
  SparkFun RockBLOCK 9604 Shield - Example04_microSD (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example expands on Example03_e-Paper. It:
    * Drives EXT_CS_1, EXT_CS_2 and SD_CS high (deselects the SPI devices)
    * Drives VP_EN high (enables the 3.3V_P peripheral power zone - which powers the e-Paper display and microSD card)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G, RGB_B and BUZZER are outputs
      (all driven low) and all other expander pins are inputs
    * Clears the e-Paper display with a full update. All later updates are partial updates:
      faster, and without the black-white reversals of a full update
    * Updating the display at 1 line per second:
        * Reads SD_DET. If no card is inserted (SD_DET is low), prints "No card inserted".
          The check repeats every second until a card is inserted
        * Mounts the card and lists the names of the files in the root folder (folders end with '/')
        * Prints the used space and the free space on the card, in Bytes
    * Places the e-Paper display into deep sleep after each line is printed
    * If the card is removed, the example goes back to checking for a card every second

  The microSD card and the e-Paper display share the SPI bus (SPI2_HOST). Each has its own chip select.
  The card is mounted with the standard ESP-IDF SD SPI host and FAT VFS (esp_vfs_fat_sdspi_mount).
  The file names are listed with opendir / readdir. Names longer than 18 characters are truncated on the display.

  The text utilities are in EPaperText.h - see Example03_e-Paper.

  Uses the sparkfun/sparkfun_ssd168x_library and espressif/esp_io_expander_tca95xx_16bit components
  (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <string.h>
#include <dirent.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/sdspi_host.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"

static const char *TAG = "Example04_microSD";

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
#define PIN_SD_DET GPIO_NUM_42   // microSD card detect: high when a card is inserted (10k pull-down)

#define SHARED_SPI_HOST SPI2_HOST // The e-Paper display and microSD card share this SPI bus
#define SD_SPI_KHZ 4000           // microSD SPI clock
#define MOUNT_POINT "/sdcard"

#define LINE_INTERVAL_MS 1000 // Print 1 line per second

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

// What the example is doing
typedef enum
{
    STATE_WAIT_FOR_CARD = 0, // Check SD_DET every second. Mount the card when it is inserted
    STATE_LIST_FILES,        // Print the root folder file names, one per second
    STATE_PRINT_USED,        // Print the used space
    STATE_PRINT_FREE,        // Print the free space
    STATE_DONE               // All done. Wait for the card to be removed
} sd_state_t;

static sd_state_t sd_state = STATE_WAIT_FOR_CARD;
static sdmmc_card_t *card = NULL;
static DIR *root_dir = NULL;
static uint64_t total_bytes = 0;
static uint64_t free_bytes = 0;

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

static bool card_inserted(void)
{
    return (gpio_get_level(PIN_SD_DET) == 1);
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

// Mount the microSD card on the shared SPI bus
static esp_err_t mount_card(void)
{
    esp_vfs_fat_sdmmc_mount_config_t mount_config = {};
    mount_config.format_if_mount_failed = false; // Never format the user's card
    mount_config.max_files = 5;
    mount_config.allocation_unit_size = 16 * 1024;

    sdmmc_host_t host = SDSPI_HOST_DEFAULT();
    host.slot = SHARED_SPI_HOST;
    host.max_freq_khz = SD_SPI_KHZ;

    sdspi_device_config_t slot_config = SDSPI_DEVICE_CONFIG_DEFAULT();
    slot_config.gpio_cs = PIN_SD_CS;
    slot_config.host_id = SHARED_SPI_HOST;

    return esp_vfs_fat_sdspi_mount(MOUNT_POINT, &host, &slot_config, &mount_config, &card);
}

// Release the card - after it has been removed (or if opening the root folder failed)
static void release_card(void)
{
    if (root_dir)
    {
        closedir(root_dir);
        root_dir = NULL;
    }
    if (card)
    {
        esp_vfs_fat_sdcard_unmount(MOUNT_POINT, card);
        card = NULL;
    }
}

// Work out the next line to print. Returns false if there is nothing to print
static bool get_next_line(char *line, size_t line_size)
{
    // Has the card been removed?
    if ((sd_state != STATE_WAIT_FOR_CARD) && !card_inserted())
    {
        release_card();
        sd_state = STATE_WAIT_FOR_CARD;
    }

    while (true)
    {
        switch (sd_state)
        {
        case STATE_WAIT_FOR_CARD:
        {
            if (!card_inserted())
            {
                snprintf(line, line_size, "No card inserted");
                return true;
            }
            esp_err_t err = mount_card();
            if (err != ESP_OK)
            {
                card = NULL;
                ESP_LOGW(TAG, "Card mount failed: %s", esp_err_to_name(err));
                snprintf(line, line_size, "Card mount failed"); // Try again in one second
                return true;
            }
            root_dir = opendir(MOUNT_POINT);
            if (!root_dir)
            {
                release_card();
                snprintf(line, line_size, "Can't open root"); // Try again in one second
                return true;
            }
            sd_state = STATE_LIST_FILES;
            snprintf(line, line_size, "Files:");
            return true;
        }

        case STATE_LIST_FILES:
        {
            struct dirent *entry = readdir(root_dir);
            if (entry)
            {
                snprintf(line, line_size, "%s%s", entry->d_name, (entry->d_type == DT_DIR) ? "/" : "");
                return true;
            }
            closedir(root_dir); // No more files
            root_dir = NULL;
            sd_state = STATE_PRINT_USED;
            break; // Go round again and print the used space
        }

        case STATE_PRINT_USED:
        {
            // esp_vfs_fat_info scans the FAT, which can take a while on a large card. Read it once
            esp_err_t err = esp_vfs_fat_info(MOUNT_POINT, &total_bytes, &free_bytes);
            if (err != ESP_OK)
            {
                ESP_LOGW(TAG, "esp_vfs_fat_info failed: %s", esp_err_to_name(err));
                snprintf(line, line_size, "Space unknown");
                sd_state = STATE_DONE;
                return true;
            }
            snprintf(line, line_size, "Used %llu B", (unsigned long long)(total_bytes - free_bytes));
            sd_state = STATE_PRINT_FREE;
            return true;
        }

        case STATE_PRINT_FREE:
            snprintf(line, line_size, "Free %llu B", (unsigned long long)free_bytes);
            sd_state = STATE_DONE;
            return true;

        case STATE_DONE:
        default:
            return false;
        }
    }
}

extern "C" void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example04_microSD");

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // SD_DET input. External 10k pull-down
    gpio_reset_pin(PIN_SD_DET);
    gpio_set_direction(PIN_SD_DET, GPIO_MODE_INPUT);
    gpio_set_pull_mode(PIN_SD_DET, GPIO_FLOATING);

    // Enable peripheral power - the e-Paper display and microSD card are powered by 3.3V_P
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
    spi_cfg.max_transfer_sz = 4000; // Enough for the microSD driver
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

    // Use partial updates from now on
    ePaper.setPartialUpdates(true);

    unsigned long last_line_time = millis_now();
    bool first_line = true;

    while (1)
    {
        // Pace the display updates at 1 line per second
        if (!first_line && ((millis_now() - last_line_time) < LINE_INTERVAL_MS))
        {
            delay_ms(10);
            continue;
        }

        char line[300];
        if (get_next_line(line, sizeof(line)))
        {
            last_line_time = millis_now();
            first_line = false;

            ePaper.printf("%s", line); // Scroll up, print on the bottom line, partial update (waits for the update to finish)
            ePaper.deepSleep();        // Deep sleep after each line
        }
        else
        {
            // Nothing to print. Check again (for card removal) in one second
            last_line_time = millis_now();
        }
    }
}
