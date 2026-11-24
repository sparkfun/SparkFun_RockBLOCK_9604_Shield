/*
  SparkFun RockBLOCK 9604 Shield - Example13_PowerSupervisor_Update (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the STM32G030 Power Supervisor firmware update function. It shows how to upload new
  firmware to the supervisor over I2C, using the STM32 system memory bootloader.

  The new firmware is in Firmware_bin.h: a const array (FIRMWARE_BIN) plus its version (FIRMWARE_BIN_VERSION).
  Firmware_bin.h is generated from the firmware binary by Firmware/STM32G030_Power_Supervisor/generate_Firmware_bin_h.py.

  The supervisor (address 0x49) is connected to the main I2C bus (SDA GPIO8, SCL GPIO9) through a PCA9306 (U7).
  The registers used here:
    * 0x06 : 8-bit  : write-only : write 0x66 to make the supervisor vector to its bootloader ("State: UPDATE")
    * 0x07 : 16-bit : read-only  : the firmware version (big-endian. MSB is major, LSB is minor. 0x0100 is v1.0)
  In the bootloader, the supervisor I2C address is 0x56. The bootloader releases the supervisor GPIO pins, so the power
  and the I2C connection stay enabled only if BUCK_EN is pulled up and PWR_EN is pulled down. (See README.md)

  The update follows ST application notes AN2606 (STM32G0 series: I2C1 on PB6 / PB7, address 0x56) and AN4221
  (the I2C bootloader protocol). Every command is the command code followed by its complement. The bootloader
  replies ACK (0x79), NACK (0x1F) or - for the "No-Stretch" commands - BUSY (0x76) while it is still working.
  The No-Stretch commands let the ESP32-S3 poll for the result, instead of the bootloader holding SCL low
  (clock stretching) for the whole erase / write. Commands used:
    * Get Version (0x01)              : the bootloader I2C protocol version
    * Get ID (0x02)                   : the product ID. 0x466 for the STM32G030 / G031 / G041
    * No-Stretch Erase (0x45)         : erase the flash pages which will hold the firmware
    * No-Stretch Write Memory (0x32)  : write the firmware
    * Read Memory (0x11)              : read the firmware back, to verify it
    * Go (0x21)                       : start the new firmware

  The STM32G030 flash is 32kB: 16 pages of 2kB. The last page (0x08007800) holds the supervisor register values
  (sleep duration etc.). Only the pages needed for the firmware are erased, so the register values are kept.
  The STM32G0 programs flash in 8-byte double-words, so the firmware is padded with 0xFF to a multiple of 8 bytes.

  This example:
    * Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed)
    * Configures the TCA9555 so that RGB_R, RGB_G and RGB_B are outputs: the RGB LED is Blue.
      (BUZZER is also an output, driven low, to keep the buzzer quiet)
    * Reads the current supervisor firmware version from register 0x07. Firmware older than v1.0 has no register 0x07:
      it is reported as "older than v1.0". If the supervisor does not answer, the version is "Unknown".
      (If the supervisor is not at 0x49 but its bootloader answers at 0x56 - e.g. a previous update failed -
      the update can continue from there)
    * Asks the user to confirm the update by typing y or Y. If the current version is unknown, it asks a second time
    * Writes 0x66 to register 0x06: the supervisor vectors to its bootloader
    * Prints the bootloader version (Get Version) and product ID (Get ID)
    * Erases, writes and verifies the firmware, printing progress messages
    * Prints a final success / failure message
    * Success: the RGB LED is Green for two seconds. Then the Go command starts the new firmware
    * Failure: the RGB LED is Red. The Go command is NOT sent, because the flash may be incomplete: the supervisor
      stays in its bootloader, so the update can be tried again (press RESET)

  After the Go command, the new supervisor firmware starts from reset. Its startup turns the main power off and back
  on, so the ESP32-S3 restarts too, and this example runs again: it prints the new firmware version and waits for
  confirmation. Nobody types y, so it does not update again.

  IMPORTANT: Do not remove power during the update. If the supervisor flash is left incomplete and the power is then
  removed, the supervisor can no longer turn the ESP32-S3 power on, and must be re-programmed through its SWD debug header.

  The console input is read directly from the USB Serial/JTAG receive FIFO, as in Example06_Serial1Loopback.

  Uses the espressif/esp_io_expander_tca95xx_16bit component (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "hal/usb_serial_jtag_ll.h"
#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "Firmware_bin.h" // The new supervisor firmware: FIRMWARE_BIN, FIRMWARE_BIN_SIZE, FIRMWARE_BIN_VERSION

static const char *TAG = "Example13";

#define PIN_VP_EN GPIO_NUM_4   // VP_EN : High enables the 3.3V_P peripheral power zone. 10k pull-down
#define PIN_I2C_SDA GPIO_NUM_8 // SDA - main I2C bus (TCA9555; STM32G030 supervisor via the PCA9306 U7)
#define PIN_I2C_SCL GPIO_NUM_9 // SCL - main I2C bus

#define TCA9555_ADDRESS 0x20

#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8 // P10
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_RGB_ALL ((uint32_t)(EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))

#define I2C_SPEED_HZ 100000 // 100kHz
#define I2C_TIMEOUT_MS 1000 // Allow for clock stretching by the bootloader

// STM32G030 power supervisor - running the supervisor firmware
#define SUPERVISOR_ADDRESS 0x49
#define SUP_REG_UPDATE 0x06           // 8-bit: write SUP_UPDATE_MAGIC to vector to the bootloader
#define SUP_REG_FIRMWARE_VERSION 0x07 // 16-bit: firmware version
#define SUP_UPDATE_MAGIC 0x66

// STM32G030 system memory bootloader (AN2606 / AN4221)
#define BOOTLOADER_ADDRESS 0x56
#define BL_ACK 0x79
#define BL_NACK 0x1F
#define BL_BUSY 0x76
#define BL_CMD_GET_VERSION 0x01
#define BL_CMD_GET_ID 0x02
#define BL_CMD_READ_MEMORY 0x11
#define BL_CMD_GO 0x21
#define BL_CMD_NS_WRITE_MEMORY 0x32 // No-Stretch Write Memory
#define BL_CMD_NS_ERASE 0x45        // No-Stretch Erase
#define STM32G030_PID 0x466         // Product ID of the STM32G030 / G031 / G041

#define BL_ACK_TIMEOUT_MS 1000    // Most commands
#define BL_ERASE_TIMEOUT_MS 10000 // The page erase. (About 22ms per page, typical)

// STM32G030 flash
#define FLASH_START 0x08000000UL
#define FLASH_PAGE_SIZE 2048UL
#define FLASH_SETTINGS_PAGE 15 // The last page holds the supervisor register values. Do not erase it

// Bytes per Write Memory / Read Memory command: the bootloader maximum. Must be a multiple of 8
#define CHUNK_SIZE 256UL

// The firmware size, padded with 0xFF to a multiple of 8 bytes (the STM32G0 programs 8-byte double-words)
#define PADDED_SIZE ((FIRMWARE_BIN_SIZE + 7UL) & ~7UL)
#define PAGES_TO_ERASE ((PADDED_SIZE + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE)

static i2c_master_dev_handle_t supervisor = NULL; // 0x49
static i2c_master_dev_handle_t bootloader = NULL; // 0x56
static i2c_master_bus_handle_t i2c_bus = NULL;
static esp_io_expander_handle_t expander = NULL;

static uint8_t last_response = 0; // The last byte read by bootloader_wait_ack - for the error messages

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

static uint32_t millis_now(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

// Wait until everything printed so far has been sent to the console
static void console_flush(void)
{
    fflush(stdout);
    fsync(fileno(stdout));
}

// ------------------------------------------------------------------------------------------------
// RGB LED (common cathode)

static void set_rgb(bool red, bool green, bool blue)
{
    uint32_t on = (red ? EXP_RGB_R : 0) | (green ? EXP_RGB_G : 0) | (blue ? EXP_RGB_B : 0);
    uint32_t off = EXP_RGB_ALL & ~on;
    if (off)
        esp_io_expander_set_level(expander, off, 0);
    if (on)
        esp_io_expander_set_level(expander, on, 1);
}

// ------------------------------------------------------------------------------------------------
// Supervisor firmware (address 0x49)

// The result of reading the firmware version
typedef enum
{
    VERSION_KNOWN,     // The supervisor returned its firmware version (v1.0 or later)
    VERSION_PRE_V1,    // The supervisor answered, but its firmware is older than v1.0: it has no register 0x07
    VERSION_UNKNOWN    // The supervisor did not answer at 0x49
} version_result_t;

// Read the firmware version from register 0x07.
// Firmware older than v1.0 has no register 0x07: it returns a single 0x00 byte for unknown registers. It also uses
// I2C clock stretching: if the controller reads more bytes than the supervisor provides, the supervisor holds SCL
// low while it waits for data which never comes, and the bus is stuck. So read the MSB (the major version) on its
// own first: firmware v1.0 and later returns a non-zero major version. Only then read both bytes
static version_result_t supervisor_read_version(uint16_t *version)
{
    if (i2c_master_probe(i2c_bus, SUPERVISOR_ADDRESS, 100) != ESP_OK) // Probe first: avoids a driver error message if it is not there
        return VERSION_UNKNOWN;
    uint8_t reg = SUP_REG_FIRMWARE_VERSION;
    uint8_t buf[2];
    if (i2c_master_transmit_receive(supervisor, &reg, 1, buf, 1, I2C_TIMEOUT_MS) != ESP_OK) // MSB only
        return VERSION_UNKNOWN;
    if (buf[0] == 0x00)
        return VERSION_PRE_V1; // No register 0x07
    if (buf[0] == 0xFF)
        return VERSION_UNKNOWN;
    if (i2c_master_transmit_receive(supervisor, &reg, 1, buf, sizeof(buf), I2C_TIMEOUT_MS) != ESP_OK) // MSB and LSB
        return VERSION_UNKNOWN;
    *version = ((uint16_t)buf[0] << 8) | buf[1];
    return VERSION_KNOWN;
}

// Write 0x66 to register 0x06: vector to the bootloader
static bool supervisor_enter_bootloader(void)
{
    uint8_t buf[2] = {SUP_REG_UPDATE, SUP_UPDATE_MAGIC};
    return (i2c_master_transmit(supervisor, buf, sizeof(buf), I2C_TIMEOUT_MS) == ESP_OK);
}

// ------------------------------------------------------------------------------------------------
// Bootloader (address 0x56) - AN4221

// Send one frame to the bootloader
static bool bootloader_send(const uint8_t *buf, size_t len)
{
    return (i2c_master_transmit(bootloader, buf, len, I2C_TIMEOUT_MS) == ESP_OK);
}

// Read bytes from the bootloader
static bool bootloader_read(uint8_t *buf, size_t len)
{
    return (i2c_master_receive(bootloader, buf, len, I2C_TIMEOUT_MS) == ESP_OK);
}

// Wait for ACK (true) or NACK (false). BUSY (No-Stretch commands) means "still working": keep reading
static bool bootloader_wait_ack(uint32_t timeout_ms)
{
    uint32_t start = millis_now();
    last_response = 0;
    while ((millis_now() - start) < timeout_ms)
    {
        if (bootloader_read(&last_response, 1))
        {
            if (last_response == BL_ACK)
                return true;
            if (last_response == BL_NACK)
                return false;
            // BL_BUSY (or anything else): try again
        }
        delay_ms(1);
    }
    return false; // Timeout
}

// Send a command: the command code followed by its complement. Then wait for ACK
static bool bootloader_command(uint8_t cmd)
{
    uint8_t frame[2] = {cmd, (uint8_t)(cmd ^ 0xFF)};
    if (!bootloader_send(frame, sizeof(frame)))
        return false;
    return bootloader_wait_ack(BL_ACK_TIMEOUT_MS);
}

// Send a 4-byte address (MSB first) plus its checksum (XOR of the four bytes). Then wait for ACK
static bool bootloader_send_address(uint32_t address)
{
    uint8_t frame[5];
    frame[0] = address >> 24;
    frame[1] = address >> 16;
    frame[2] = address >> 8;
    frame[3] = address;
    frame[4] = frame[0] ^ frame[1] ^ frame[2] ^ frame[3];
    if (!bootloader_send(frame, sizeof(frame)))
        return false;
    return bootloader_wait_ack(BL_ACK_TIMEOUT_MS);
}

// Print why an I2C transfer failed, and the SDA / SCL levels. Then reset the bus: i2c_master_bus_reset() clocks SCL
// (up to 9 pulses) until SDA is released, then sends a STOP. It also recovers the I2C driver after a timeout
static void i2c_recover(const char *what, esp_err_t err)
{
    printf("%s failed (%s). SDA (GPIO%d) = %d, SCL (GPIO%d) = %d\n", what, esp_err_to_name(err), PIN_I2C_SDA,
           gpio_get_level(PIN_I2C_SDA), PIN_I2C_SCL, gpio_get_level(PIN_I2C_SCL));
    if (i2c_master_bus_reset(i2c_bus) != ESP_OK)
        printf("I2C bus reset failed. SDA (GPIO%d) = %d, SCL (GPIO%d) = %d\n", PIN_I2C_SDA, gpio_get_level(PIN_I2C_SDA),
               PIN_I2C_SCL, gpio_get_level(PIN_I2C_SCL));
}

// Get Version (0x01): returns the bootloader I2C protocol version, e.g. 0x12 is v1.2.
// The bootloader is not probed first: an address-only transfer (no command byte) is not part of the AN4221 protocol,
// and the bootloader may hold SCL low after one. So send the command straight away
static esp_err_t bootloader_get_version(uint8_t *version)
{
    uint8_t frame[2] = {BL_CMD_GET_VERSION, (uint8_t)(BL_CMD_GET_VERSION ^ 0xFF)};
    esp_err_t err = i2c_master_transmit(bootloader, frame, sizeof(frame), I2C_TIMEOUT_MS);
    if (err != ESP_OK)
        return err;
    if (!bootloader_wait_ack(BL_ACK_TIMEOUT_MS))
        return ESP_ERR_INVALID_RESPONSE;
    err = i2c_master_receive(bootloader, version, 1, I2C_TIMEOUT_MS);
    if (err != ESP_OK)
        return err;
    if (!bootloader_wait_ack(BL_ACK_TIMEOUT_MS))
        return ESP_ERR_INVALID_RESPONSE;
    return ESP_OK;
}

// Get ID (0x02): returns the product ID. The bootloader sends N (the number of bytes - 1: 1) then the two PID bytes
static bool bootloader_get_id(uint16_t *pid)
{
    if (!bootloader_command(BL_CMD_GET_ID))
        return false;
    uint8_t buf[3];
    if (!bootloader_read(buf, sizeof(buf)))
        return false;
    if (buf[0] != 1)
        return false;
    *pid = ((uint16_t)buf[1] << 8) | buf[2];
    return bootloader_wait_ack(BL_ACK_TIMEOUT_MS);
}

// No-Stretch Erase (0x45): erase pages 0 to (num_pages - 1).
// Frame 1: the number of pages - 1 (2 bytes, MSB first) + checksum. Frame 2: the page numbers (2 bytes each, MSB first) + checksum
static bool bootloader_erase_pages(uint16_t num_pages)
{
    if (!bootloader_command(BL_CMD_NS_ERASE))
        return false;

    uint8_t count_frame[3];
    count_frame[0] = (num_pages - 1) >> 8;
    count_frame[1] = (num_pages - 1) & 0xFF;
    count_frame[2] = count_frame[0] ^ count_frame[1];
    if (!bootloader_send(count_frame, sizeof(count_frame)) || !bootloader_wait_ack(BL_ACK_TIMEOUT_MS))
        return false;

    uint8_t page_frame[2 * FLASH_SETTINGS_PAGE + 1];
    uint8_t checksum = 0;
    size_t len = 0;
    for (uint16_t page = 0; page < num_pages; page++)
    {
        page_frame[len++] = page >> 8;
        page_frame[len++] = page & 0xFF;
        checksum ^= (page >> 8) ^ (page & 0xFF);
    }
    page_frame[len++] = checksum;
    if (!bootloader_send(page_frame, len))
        return false;
    return bootloader_wait_ack(BL_ERASE_TIMEOUT_MS); // BUSY until the erase is complete
}

// No-Stretch Write Memory (0x32): write len (1 - 256, multiple of 8) bytes at address (8-byte aligned).
// Frame: N (len - 1), the data, checksum (XOR of N and the data)
static bool bootloader_write_memory(uint32_t address, const uint8_t *data, uint32_t len)
{
    if (!bootloader_command(BL_CMD_NS_WRITE_MEMORY) || !bootloader_send_address(address))
        return false;

    uint8_t frame[CHUNK_SIZE + 2];
    frame[0] = len - 1;
    uint8_t checksum = frame[0];
    for (uint32_t i = 0; i < len; i++)
    {
        frame[1 + i] = data[i];
        checksum ^= data[i];
    }
    frame[1 + len] = checksum;
    if (!bootloader_send(frame, len + 2))
        return false;
    return bootloader_wait_ack(BL_ACK_TIMEOUT_MS); // BUSY until the data has been programmed
}

// Read Memory (0x11): read len (1 - 256) bytes from address. Frame: N (len - 1) + its complement
static bool bootloader_read_memory(uint32_t address, uint8_t *data, uint32_t len)
{
    if (!bootloader_command(BL_CMD_READ_MEMORY) || !bootloader_send_address(address))
        return false;

    uint8_t frame[2] = {(uint8_t)(len - 1), (uint8_t)((len - 1) ^ 0xFF)};
    if (!bootloader_send(frame, sizeof(frame)) || !bootloader_wait_ack(BL_ACK_TIMEOUT_MS))
        return false;
    return bootloader_read(data, len);
}

// Go (0x21): the bootloader jumps to the reset handler of the code at address
static bool bootloader_go(uint32_t address)
{
    return bootloader_command(BL_CMD_GO) && bootloader_send_address(address);
}

// Copy part of the padded firmware into buf. The bytes after the end of FIRMWARE_BIN are 0xFF
static void get_firmware_chunk(uint32_t offset, uint8_t *buf, uint32_t len)
{
    for (uint32_t i = 0; i < len; i++)
        buf[i] = ((offset + i) < FIRMWARE_BIN_SIZE) ? FIRMWARE_BIN[offset + i] : 0xFF;
}

// ------------------------------------------------------------------------------------------------
// Console

// Read one character from the console (USB Serial/JTAG). Returns -1 if nothing has been typed
static int console_read_char(void)
{
    uint8_t c;
    if (usb_serial_jtag_ll_read_rxfifo(&c, 1) == 1)
        return c;
    return -1;
}

// Ask the user to confirm. Returns true if they typed y or Y
static bool confirm(const char *question)
{
    while (console_read_char() >= 0) // Discard anything typed earlier
        ;

    printf("%s\n", question);
    printf("Type y or Y to continue. Type anything else to cancel.\n");
    console_flush();

    int c;
    while ((c = console_read_char()) < 0)
        delay_ms(10);

    delay_ms(100); // Discard the rest of the line (e.g. the line ending)
    while (console_read_char() >= 0)
        ;

    return ((c == 'y') || (c == 'Y'));
}

// ------------------------------------------------------------------------------------------------
// The update. Returns true on success. Prints progress and error messages

static bool update_firmware(bool already_in_bootloader)
{
    if (PAGES_TO_ERASE > FLASH_SETTINGS_PAGE) // Never erase the settings page
    {
        printf("Error: the firmware is too large: it would overwrite the settings page\n");
        return false;
    }

    if (!already_in_bootloader)
    {
        printf("Instructing the supervisor to vector to its bootloader (register 0x06 = 0x66)...\n");
        if (!supervisor_enter_bootloader())
        {
            printf("Error: the supervisor did not acknowledge the write\n");
            return false;
        }
    }

    // Wait for the bootloader to start: try Get Version until it answers.
    // After a failed attempt, print why and reset the I2C bus, so a stuck bus or I2C driver does not stop the next attempt
    printf("Waiting for the bootloader (I2C address 0x56)...\n");
    uint8_t bl_version = 0;
    bool found = false;
    if (!already_in_bootloader)
        delay_ms(500); // Give the supervisor time to vector to its bootloader and configure its I2C
    for (int attempt = 0; (attempt < 10) && !found; attempt++)
    {
        if (attempt > 0)
            delay_ms(200);
        esp_err_t err = bootloader_get_version(&bl_version);
        found = (err == ESP_OK);
        if (!found)
        {
            printf("Attempt %d: ", attempt + 1);
            i2c_recover("Get Version", err);
        }
    }
    if (!found)
    {
        printf("Error: the bootloader did not respond to Get Version\n");
        return false;
    }
    printf("Bootloader I2C protocol version (Get Version): v%u.%u (0x%02X)\n", bl_version >> 4, bl_version & 0x0F, bl_version);

    uint16_t pid;
    if (!bootloader_get_id(&pid))
    {
        printf("Error: Get ID failed (response 0x%02X)\n", last_response);
        return false;
    }
    printf("Product ID (Get ID): 0x%03X%s\n", pid, (pid == STM32G030_PID) ? " (STM32G030 / G031 / G041)" : "");
    if (pid != STM32G030_PID)
    {
        printf("Error: this is not an STM32G030. The update has not been started\n");
        return false;
    }

    // Erase the pages which will hold the firmware. The settings page is not erased
    printf("Erasing %lu pages (0x%08lX - 0x%08lX)...\n", (unsigned long)PAGES_TO_ERASE, (unsigned long)FLASH_START,
           (unsigned long)(FLASH_START + (PAGES_TO_ERASE * FLASH_PAGE_SIZE) - 1));
    console_flush();
    uint32_t start = millis_now();
    if (!bootloader_erase_pages(PAGES_TO_ERASE))
    {
        printf("Error: erase failed (response 0x%02X)\n", last_response);
        return false;
    }
    printf("Erase complete (%lu ms)\n", (unsigned long)(millis_now() - start));

    // Write the firmware
    printf("Writing %lu bytes...\n", (unsigned long)PADDED_SIZE);
    start = millis_now();
    static uint8_t chunk[CHUNK_SIZE];
    for (uint32_t offset = 0; offset < PADDED_SIZE; offset += CHUNK_SIZE)
    {
        uint32_t len = ((PADDED_SIZE - offset) < CHUNK_SIZE) ? (PADDED_SIZE - offset) : CHUNK_SIZE;
        get_firmware_chunk(offset, chunk, len);
        if (!bootloader_write_memory(FLASH_START + offset, chunk, len))
        {
            printf("Error: write failed at 0x%08lX (response 0x%02X)\n", (unsigned long)(FLASH_START + offset), last_response);
            return false;
        }
        if ((((offset + len) % 4096) == 0) || ((offset + len) == PADDED_SIZE)) // Progress every 4kB
        {
            printf("  Written %5lu / %lu bytes (%3lu%%)\n", (unsigned long)(offset + len), (unsigned long)PADDED_SIZE,
                   (unsigned long)(((offset + len) * 100) / PADDED_SIZE));
            console_flush();
        }
    }
    printf("Write complete (%lu ms)\n", (unsigned long)(millis_now() - start));

    // Verify: read the firmware back and compare
    printf("Verifying...\n");
    console_flush();
    start = millis_now();
    static uint8_t read_back[CHUNK_SIZE];
    for (uint32_t offset = 0; offset < PADDED_SIZE; offset += CHUNK_SIZE)
    {
        uint32_t len = ((PADDED_SIZE - offset) < CHUNK_SIZE) ? (PADDED_SIZE - offset) : CHUNK_SIZE;
        get_firmware_chunk(offset, chunk, len);
        if (!bootloader_read_memory(FLASH_START + offset, read_back, len))
        {
            printf("Error: read failed at 0x%08lX (response 0x%02X)\n", (unsigned long)(FLASH_START + offset), last_response);
            return false;
        }
        for (uint32_t i = 0; i < len; i++)
        {
            if (read_back[i] != chunk[i])
            {
                printf("Error: verify failed at 0x%08lX: read 0x%02X, expected 0x%02X\n", (unsigned long)(FLASH_START + offset + i),
                       read_back[i], chunk[i]);
                return false;
            }
        }
    }
    printf("Verify complete (%lu ms)\n", (unsigned long)(millis_now() - start));

    return true;
}

// ------------------------------------------------------------------------------------------------

void app_main(void)
{
    // Disable peripheral power - it is not needed
    gpio_reset_pin(PIN_VP_EN);
    gpio_set_level(PIN_VP_EN, 0);
    gpio_set_direction(PIN_VP_EN, GPIO_MODE_OUTPUT);
    gpio_set_level(PIN_VP_EN, 0);

    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    printf("SparkFun RockBLOCK 9604 Shield - Example13_PowerSupervisor_Update\n");

    // Create the I2C master bus
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // The Shield has 2.2k pull-ups too (JP5)
    };
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &i2c_bus));

    // Recover the I2C bus. The ESP32-S3 can be reset (e.g. by RESET or by reflashing) part-way through an I2C
    // transfer, while the TCA9555 and the supervisor stay powered. A device left part-way through a byte can hold
    // SDA low. i2c_master_bus_reset() clocks SCL (up to 9 pulses) until SDA is released, then sends a STOP
    if (i2c_master_bus_reset(i2c_bus) != ESP_OK)
        ESP_LOGW(TAG, "I2C bus reset failed. SDA (GPIO%d) = %d, SCL (GPIO%d) = %d", PIN_I2C_SDA, gpio_get_level(PIN_I2C_SDA),
                 PIN_I2C_SCL, gpio_get_level(PIN_I2C_SCL));

    // TCA9555: RGB_R, RGB_G and RGB_B outputs - the RGB LED is Blue. BUZZER output, driven low
    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
    {
        ESP_LOGE(TAG, "TCA9555 not detected. SDA (GPIO%d) = %d, SCL (GPIO%d) = %d. Please check the I2C connections. Freezing...",
                 PIN_I2C_SDA, gpio_get_level(PIN_I2C_SDA), PIN_I2C_SCL, gpio_get_level(PIN_I2C_SCL));
        while (1)
            delay_ms(1000);
    }
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));
    // Note: esp_io_expander only allows the level of an output to be set, so set the direction first
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_BUZZER | EXP_RGB_ALL, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_BUZZER, 0));
    set_rgb(false, false, true); // Blue
    printf("TCA9555 configured. RGB LED is Blue\n");

    // Add the supervisor (0x49) and its bootloader (0x56) to the I2C bus
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SUPERVISOR_ADDRESS,
        .scl_speed_hz = I2C_SPEED_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c_bus, &dev_cfg, &supervisor));
    dev_cfg.device_address = BOOTLOADER_ADDRESS;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c_bus, &dev_cfg, &bootloader));

    // The current firmware version
    uint16_t current_version = 0;
    version_result_t version_result = supervisor_read_version(&current_version);
    bool already_in_bootloader = false;
    if (version_result == VERSION_KNOWN)
        printf("Current supervisor firmware version: v%u.%u (0x%04X)\n", current_version >> 8, current_version & 0xFF, current_version);
    else if (version_result == VERSION_PRE_V1)
        printf("Current supervisor firmware version: older than v1.0 (no version register)\n");
    else
        printf("Current supervisor firmware version: Unknown\n");

    if (version_result == VERSION_UNKNOWN)
    {
        // Is the supervisor already in its bootloader? (E.g. a previous update failed)
        uint8_t bl_version;
        esp_err_t err = bootloader_get_version(&bl_version);
        if (err == ESP_OK)
        {
            already_in_bootloader = true;
            printf("The supervisor is already in its bootloader (address 0x56). A previous update may have failed\n");
        }
        else
        {
            i2c_recover("Get Version", err); // Clears the bus and the I2C driver if the bootloader did not answer
            printf("Warning: the supervisor did not respond at 0x49 or at 0x56\n");
        }
    }

    printf("New supervisor firmware version (Firmware_bin.h): v%u.%u (0x%04X), %lu bytes\n", FIRMWARE_BIN_VERSION >> 8,
           FIRMWARE_BIN_VERSION & 0xFF, FIRMWARE_BIN_VERSION, (unsigned long)FIRMWARE_BIN_SIZE);

    // Ask the user to confirm the update. If the current version is unknown, ask twice
    bool confirmed = confirm("Update the power supervisor firmware?");
    if (confirmed && (version_result == VERSION_UNKNOWN))
        confirmed = confirm("Current firmware version is unknown. Are you sure?");
    if (!confirmed)
    {
        printf("Update cancelled. Press RESET to start again\n");
        set_rgb(false, false, false);
        while (1)
            delay_ms(1000);
    }

    bool success = update_firmware(already_in_bootloader);

    if (success)
    {
        printf("SUCCESS: the power supervisor firmware has been updated\n");
        set_rgb(false, true, false); // Green
        delay_ms(2000);

        // Start the new firmware. It begins by turning the main power off and back on, so the ESP32-S3 restarts too
        printf("Sending Go: the supervisor will restart. Its startup turns the power off and back on, so the ESP32-S3 will restart too\n");
        console_flush();
        delay_ms(100);
        if (!bootloader_go(FLASH_START))
            printf("Go command failed! Press RESET to try again\n");
    }
    else
    {
        printf("FAILURE: the power supervisor firmware update failed\n");
        printf("Go has NOT been sent: the supervisor stays in its bootloader. Press RESET to try again\n");
        printf("Do not remove the power until the update has succeeded\n");
        set_rgb(true, false, false); // Red
        delay_ms(2000);
    }

    while (1)
        delay_ms(1000); // Nothing to do. (After a successful update, the power is turned off and on again)
}
