/*
  SparkFun RockBLOCK 9604 Shield - Example12_PowerSupervisor_Sleep (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the STM32G030 Power Supervisor Sleep function.

  The STM32G030 power supervisor controls the power to the rest of the Shield: the ESP32-S3, the RockBLOCK
  and the peripherals. When it is told to sleep, it turns off the AP63357 buck regulator and the LM66200
  power switch - even when the Shield is powered by USB - so the ESP32-S3 is powered off too. After the
  sleep duration, the supervisor turns the power back on and the ESP32-S3 starts again from reset.

  The supervisor is an I2C peripheral at address 0x49. It is connected to the main I2C bus (SDA GPIO8,
  SCL GPIO9) through a PCA9306 (U7), which the supervisor enables whenever it is awake.
  Its registers (see Firmware/STM32G030_Power_Supervisor for full details):
    * 0x00 : 16-bit (big-endian) : read-write : sleep duration in seconds (5 - 43200)
    * 0x01 : 8-bit               : read-write : wake on motion: 0x00 disabled, 0x01 enabled
    * 0x02 : 8-bit               : read-write : wake on sound: 0x00 disabled, 0x01 enabled
    * 0x04 : 16-bit (big-endian) : read-only  : instantaneous MIC ADC reading (12-bit: 0 - 4095)
    * 0x05 : 8-bit               : write-only : write 0x55 to put the supervisor (and the Shield) to sleep
    * 0x07 : 16-bit (big-endian) : read-only  : firmware version (MSB major, LSB minor: 0x0100 is v1.0)
  To write: START, 0x49 + W, register, data bytes (MSB first), STOP
  To read : START, 0x49 + W, register, repeated START, 0x49 + R, read 1 or 2 bytes (MSB first), STOP

  The LSM6DSOX IMU is powered from the supervisor's 3.3V rail, so it stays powered while the Shield sleeps. It is on
  the supervisor's I2C bus, and the ESP32-S3 reaches it at address 0x6B through the PCA9306 (U7). This example puts
  it into its lowest power state, so it draws as little current as possible during the sleep.

  This example:
    * Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G and RGB_B are outputs, driven high:
      the RGB LED is White while the ESP32-S3 is awake. (BUZZER is also an output, driven low, to keep the
      buzzer quiet)
    * Reads the supervisor firmware version from register 0x07
    * Disables wake-on-motion (register 0x01 = 0x00) and wake-on-sound (register 0x02 = 0x00). Reads them back
    * Puts the LSM6DSOX IMU into its lowest power state: the accelerometer and gyroscope are powered down, and its
      interrupts are disabled and cleared. Prints its WHO_AM_I value
    * Writes 0x000A to supervisor register 0x00: sleep duration 10 seconds. Prints if the write succeeded
    * Reads register 0x00 back, to confirm the sleep duration
    * Every second for 10 seconds, reads the MIC ADC value from register 0x04 and prints it in decimal
    * Turns the RGB LED off, prints "Going to sleep...", and waits for the print to complete
    * Writes 0x55 to register 0x05 - the supervisor turns off the power for 10 seconds
    * If the ESP32-S3 is still running one second later, the sleep failed: it prints
      "Hey! I am still awake!" every second. (The code should never reach this point...)

  When the sleep works, the USB serial port disappears (the ESP32-S3 is powered off), the RGB LED and the
  SUP LED are off for 10 seconds, then the Shield powers up and the example runs again from the start.
  Restart the monitor (idf.py -p PORT monitor) to see the output again.

  Note: the example runs again after every wake, so the ESP32-S3 is only awake for about 11 seconds at a
  time: it sleeps, wakes, and sleeps again. To upload different code, either upload during the awake window,
  or hold the BOOT button and press RESET to enter download mode. The sleep command is never sent in
  download mode, so the power stays on.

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
#include "esp_err.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

static const char *TAG = "Example12";

#define PIN_VP_EN GPIO_NUM_4   // VP_EN : High enables the 3.3V_P peripheral power zone. 10k pull-down
#define PIN_I2C_SDA GPIO_NUM_8 // SDA - main I2C bus (TCA9555; STM32G030 supervisor and LSM6DSOX via the PCA9306 U7)
#define PIN_I2C_SCL GPIO_NUM_9 // SCL - main I2C bus

#define TCA9555_ADDRESS 0x20

#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8 // P10
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_RGB_ALL ((uint32_t)(EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))

// STM32G030 power supervisor
#define SUPERVISOR_ADDRESS 0x49
#define SUPERVISOR_I2C_HZ 100000 // 100kHz
#define SUPERVISOR_TIMEOUT_MS 1000 // Allow for clock stretching while the supervisor saves a register to flash
#define FLASH_SAVE_MS 100          // Time for the supervisor to save a changed register to flash
#define SUP_REG_SLEEP_DURATION 0x00   // 16-bit: sleep duration in seconds
#define SUP_REG_WAKE_ON_MOTION 0x01   // 8-bit: 0x00 disabled, 0x01 enabled
#define SUP_REG_WAKE_ON_SOUND 0x02    // 8-bit: 0x00 disabled, 0x01 enabled
#define SUP_REG_MIC_READING 0x04      // 16-bit: instantaneous MIC ADC reading
#define SUP_REG_SLEEP 0x05            // 8-bit: write SUP_SLEEP_MAGIC to sleep
#define SUP_REG_FIRMWARE_VERSION 0x07 // 16-bit: firmware version
#define SUP_SLEEP_MAGIC 0x55

#define SLEEP_DURATION_SECONDS 10 // 0x000A
#define MIC_READINGS 10           // Read the MIC once per second for 10 seconds

// LSM6DSOX IMU - SDO/SA0 is pulled up: address 0x6B
#define IMU_ADDRESS 0x6B
#define IMU_TIMEOUT_MS 100
#define IMU_WHO_AM_I_VALUE 0x6C // LSM6DSO and LSM6DSOX

// LSM6DSOX registers (see the LSM6DSOX datasheet)
#define IMU_WHO_AM_I 0x0F
#define IMU_CTRL1_XL 0x10    // ODR_XL[3:0] FS_XL[1:0] LPF2_XL_EN 0
#define IMU_CTRL2_G 0x11     // ODR_G[3:0] FS_G[1:0] FS_125 0
#define IMU_CTRL3_C 0x12     // BOOT BDU H_LACTIVE PP_OD SIM IF_INC 0 SW_RESET
#define IMU_ALL_INT_SRC 0x1A // TIMESTAMP_ENDCOUNT 0 SLEEP_CHANGE_IA D6D_IA DOUBLE_TAP SINGLE_TAP WU_IA FF_IA
#define IMU_WAKE_UP_SRC 0x1B // 0 SLEEP_CHANGE_IA FF_IA SLEEP_STATE WU_IA X_WU Y_WU Z_WU
#define IMU_TAP_CFG0 0x56    // 0 INT_CLR_ON_READ SLEEP_STATUS_ON_INT SLOPE_FDS TAP_X_EN TAP_Y_EN TAP_Z_EN LIR
#define IMU_TAP_CFG2 0x58    // INTERRUPTS_ENABLE INACT_EN[1:0] TAP_THS_Y[4:0]
#define IMU_MD1_CFG 0x5E     // INT1 routing
#define IMU_MD2_CFG 0x5F     // INT2 routing

#define IMU_CTRL3_C_VALUE 0x64 // BDU = 1, H_LACTIVE = 1 (interrupts active low), PP_OD = 0 (push-pull), IF_INC = 1

static i2c_master_dev_handle_t supervisor = NULL;
static i2c_master_dev_handle_t imu = NULL;

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

// When registers 0x00 - 0x03 are changed, the supervisor saves them to flash straight away. The flash page erase
// takes about 20 - 40ms, and the supervisor cannot service I2C while the flash is busy: it holds SCL low (clock
// stretching) until it has finished. So, after a write, wait FLASH_SAVE_MS before the next I2C transaction.
// (The TCA9555 and the LSM6DSOX share the bus, so this applies to them too)

// Write a 16-bit value (MSB first) to a supervisor register. Then wait for the flash save
static esp_err_t supervisor_write16(uint8_t reg, uint16_t value)
{
    uint8_t buf[3] = {reg, (uint8_t)(value >> 8), (uint8_t)(value & 0xFF)};
    esp_err_t err = i2c_master_transmit(supervisor, buf, sizeof(buf), SUPERVISOR_TIMEOUT_MS);
    delay_ms(FLASH_SAVE_MS);
    return err;
}

// Write an 8-bit value to a supervisor register. Then wait for the flash save
static esp_err_t supervisor_write8(uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    esp_err_t err = i2c_master_transmit(supervisor, buf, sizeof(buf), SUPERVISOR_TIMEOUT_MS);
    delay_ms(FLASH_SAVE_MS);
    return err;
}

// Read a 16-bit value (MSB first) from a supervisor register: register write, repeated start, 2-byte read
static esp_err_t supervisor_read16(uint8_t reg, uint16_t *value)
{
    uint8_t buf[2];
    esp_err_t err = i2c_master_transmit_receive(supervisor, &reg, 1, buf, sizeof(buf), SUPERVISOR_TIMEOUT_MS);
    if (err == ESP_OK)
        *value = ((uint16_t)buf[0] << 8) | buf[1];
    return err;
}

// Read an 8-bit value from a supervisor register: register write, repeated start, 1-byte read
static esp_err_t supervisor_read8(uint8_t reg, uint8_t *value)
{
    return i2c_master_transmit_receive(supervisor, &reg, 1, value, 1, SUPERVISOR_TIMEOUT_MS);
}

// The result of reading the firmware version
typedef enum
{
    VERSION_KNOWN,  // The supervisor returned its firmware version (v1.0 or later)
    VERSION_PRE_V1, // The supervisor answered, but its firmware is older than v1.0: it has no register 0x07
    VERSION_UNKNOWN // The supervisor did not answer
} version_result_t;

// Read the firmware version from register 0x07.
// Firmware older than v1.0 has no register 0x07: it returns a single 0x00 byte for unknown registers. It also uses
// I2C clock stretching: if the controller reads more bytes than the supervisor provides, the supervisor holds SCL
// low while it waits for data which never comes, and the bus is stuck. So read the MSB (the major version) on its
// own first: firmware v1.0 and later returns a non-zero major version. Only then read both bytes
static version_result_t supervisor_read_version(uint16_t *version)
{
    uint8_t msb;
    if (supervisor_read8(SUP_REG_FIRMWARE_VERSION, &msb) != ESP_OK) // MSB only
        return VERSION_UNKNOWN;
    if (msb == 0x00)
        return VERSION_PRE_V1; // No register 0x07
    if (msb == 0xFF)
        return VERSION_UNKNOWN;
    if (supervisor_read16(SUP_REG_FIRMWARE_VERSION, version) != ESP_OK) // MSB and LSB
        return VERSION_UNKNOWN;
    return VERSION_KNOWN;
}

// Wait until everything printed so far has been sent to the console
static void console_flush(void)
{
    fflush(stdout);
    fsync(fileno(stdout));
    delay_ms(100); // Give the USB host time to collect the data
}

// ------------------------------------------------------------------------------------------------
// LSM6DSOX IMU (address 0x6B)

// Write an IMU register. Returns true on success
static bool imu_write(uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    return (i2c_master_transmit(imu, buf, sizeof(buf), IMU_TIMEOUT_MS) == ESP_OK);
}

// Read an IMU register: register write, repeated start, 1-byte read. Returns true on success
static bool imu_read(uint8_t reg, uint8_t *value)
{
    return (i2c_master_transmit_receive(imu, &reg, 1, value, 1, IMU_TIMEOUT_MS) == ESP_OK);
}

// Put the LSM6DSOX IMU into its lowest power state. The IMU is powered from the supervisor's 3.3V rail, so it stays
// powered while the Shield sleeps:
//   * The accelerometer and the gyroscope are powered down (ODR = 0). In power-down mode, the LSM6DSOX draws about
//     3uA (typical)
//   * No interrupts are routed to INT1 or INT2, the basic interrupts are disabled, and any latched interrupt is cleared
//   * INT1 is active-low and push-pull (H_LACTIVE = 1, PP_OD = 0), so the IMU drives INT1 high: inactive for the
//     supervisor's wake-on-motion input. (With the default active-high setting, INT1 would be driven low when
//     inactive, and current would flow through any pull-up on the supervisor's IMU_INT1 input)
//   * The embedded functions, the FIFO and the timestamp counter are not used: they are off at power-on
// This is the same as the interrupt disable in Example15_PowerSupervisor_WakeOnMotion, plus MD2_CFG.
// Returns true on success
static bool imu_low_power(void)
{
    bool ok = true;
    ok &= imu_write(IMU_MD1_CFG, 0x00);              // Nothing routed to INT1
    ok &= imu_write(IMU_MD2_CFG, 0x00);              // Nothing routed to INT2
    ok &= imu_write(IMU_TAP_CFG2, 0x00);             // INTERRUPTS_ENABLE = 0
    ok &= imu_write(IMU_TAP_CFG0, 0x00);             // LIR = 0: not latched
    ok &= imu_write(IMU_CTRL3_C, IMU_CTRL3_C_VALUE); // INT1 active-low, push-pull
    ok &= imu_write(IMU_CTRL1_XL, 0x00);             // Accelerometer power-down
    ok &= imu_write(IMU_CTRL2_G, 0x00);              // Gyroscope power-down
    uint8_t value;
    ok &= imu_read(IMU_WAKE_UP_SRC, &value); // Reading the status registers clears any latched interrupt
    ok &= imu_read(IMU_ALL_INT_SRC, &value);
    return ok;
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
    printf("SparkFun RockBLOCK 9604 Shield - Example12_PowerSupervisor_Sleep\n");

    // Create the I2C master bus
    i2c_master_bus_config_t bus_cfg = {
        .i2c_port = I2C_NUM_0,
        .sda_io_num = PIN_I2C_SDA,
        .scl_io_num = PIN_I2C_SCL,
        .clk_source = I2C_CLK_SRC_DEFAULT,
        .glitch_ignore_cnt = 7,
        .flags.enable_internal_pullup = true, // The Shield has 2.2k pull-ups too (JP5)
    };
    i2c_master_bus_handle_t i2c_bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &i2c_bus));

    // TCA9555: RGB_R, RGB_G and RGB_B outputs, driven high - the RGB LED is White. BUZZER output, driven low
    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            delay_ms(1000);
    }
    esp_io_expander_handle_t expander = NULL;
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));
    // Note: esp_io_expander only allows the level of an output to be set, so set the direction first.
    // (The TCA9555 output register powers up high, so the RGB pins go straight to high - White)
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_BUZZER | EXP_RGB_ALL, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_BUZZER, 0));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_RGB_ALL, 1));
    printf("TCA9555 configured. RGB LED is White\n");

    // Add the power supervisor and the IMU to the I2C bus
    i2c_device_config_t sup_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SUPERVISOR_ADDRESS,
        .scl_speed_hz = SUPERVISOR_I2C_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c_bus, &sup_cfg, &supervisor));
    sup_cfg.device_address = IMU_ADDRESS;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c_bus, &sup_cfg, &imu));


    // The supervisor firmware version
    uint16_t version = 0;
    version_result_t version_result = supervisor_read_version(&version);
    if (version_result == VERSION_KNOWN)
        printf("Supervisor firmware version: v%u.%u (0x%04X)\n", version >> 8, version & 0xFF, version);
    else if (version_result == VERSION_PRE_V1)
        printf("Supervisor firmware version: older than v1.0 (no version register)\n");
    else
        printf("Supervisor firmware version: Unknown\n");

    // Disable wake-on-motion: write 0x00 to register 0x01. Read it back
    esp_err_t err = supervisor_write8(SUP_REG_WAKE_ON_MOTION, 0x00);
    if (err != ESP_OK)
        printf("Wake-on-motion write failed (%s)!\n", esp_err_to_name(err));
    uint8_t value8;
    err = supervisor_read8(SUP_REG_WAKE_ON_MOTION, &value8);
    if (err == ESP_OK)
        printf("Wake-on-motion (register 0x01) is 0x%02X : %s\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
    else
        printf("Wake-on-motion read failed (%s)!\n", esp_err_to_name(err));

    // Disable wake-on-sound: write 0x00 to register 0x02. Read it back
    err = supervisor_write8(SUP_REG_WAKE_ON_SOUND, 0x00);
    if (err != ESP_OK)
        printf("Wake-on-sound write failed (%s)!\n", esp_err_to_name(err));
    err = supervisor_read8(SUP_REG_WAKE_ON_SOUND, &value8);
    if (err == ESP_OK)
        printf("Wake-on-sound (register 0x02) is 0x%02X : %s\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
    else
        printf("Wake-on-sound read failed (%s)!\n", esp_err_to_name(err));

    // Put the LSM6DSOX IMU into its lowest power state, so it draws as little current as possible while the Shield sleeps
    uint8_t who_am_i = 0;
    if (imu_read(IMU_WHO_AM_I, &who_am_i) && (who_am_i == IMU_WHO_AM_I_VALUE))
    {
        printf("LSM6DSOX detected (WHO_AM_I = 0x%02X)\n", who_am_i);
        if (imu_low_power())
            printf("LSM6DSOX in power-down mode: accelerometer and gyroscope off, interrupts disabled\n");
        else
            printf("LSM6DSOX power-down failed!\n");
    }
    else
    {
        printf("LSM6DSOX not detected at 0x%02X (WHO_AM_I = 0x%02X)! It may draw more current during sleep\n", IMU_ADDRESS, who_am_i);
        printf("(If INT1 was high when the IMU powered up, the IMU disables I2C and only I3C is active. See README.md)\n");
    }

    // Set the sleep duration: write 0x000A to supervisor register 0x00
    err = supervisor_write16(SUP_REG_SLEEP_DURATION, SLEEP_DURATION_SECONDS);
    if (err == ESP_OK)
        printf("Sleep duration write (register 0x00 = 0x%04X) succeeded\n", SLEEP_DURATION_SECONDS);
    else
        printf("Sleep duration write failed (%s)! Is the supervisor awake and is I2C_ISO high?\n", esp_err_to_name(err));

    // Confirm the sleep duration: read register 0x00
    uint16_t duration;
    err = supervisor_read16(SUP_REG_SLEEP_DURATION, &duration);
    if (err == ESP_OK)
        printf("Sleep duration (register 0x00) is 0x%04X : %u seconds\n", duration, duration);
    else
        printf("Sleep duration read failed (%s)!\n", esp_err_to_name(err));

    // Every second for 10 seconds: read the MIC ADC value from register 0x04
    for (int i = 1; i <= MIC_READINGS; i++)
    {
        delay_ms(1000);
        uint16_t mic;
        err = supervisor_read16(SUP_REG_MIC_READING, &mic);
        if (err == ESP_OK)
            printf("MIC (register 0x04): %u\n", mic);
        else
            printf("MIC read failed (%s)!\n", esp_err_to_name(err));
    }

    // Turn the RGB LED off
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_RGB_ALL, 0));

    // Print "Going to sleep..." and wait for the print to complete
    printf("Going to sleep...\n");
    console_flush();

    // Tell the supervisor to sleep (for the 10 seconds configured in register 0x00).
    // The supervisor turns off the ESP32-S3's power. The write may not be acknowledged if power is lost
    // before the I2C transaction completes - the result is ignored
    (void)supervisor_write8(SUP_REG_SLEEP, SUP_SLEEP_MAGIC);

    delay_ms(1000);

    // The code should never reach this point... The ESP32-S3 should be powered off
    while (true)
    {
        printf("Hey! I am still awake!\n");
        delay_ms(1000);
    }
}
