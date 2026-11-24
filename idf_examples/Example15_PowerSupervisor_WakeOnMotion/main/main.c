/*
  SparkFun RockBLOCK 9604 Shield - Example15_PowerSupervisor_WakeOnMotion (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the STM32G030 Power Supervisor wake-on-motion function.

  The STM32G030 power supervisor controls the power to the rest of the Shield: the ESP32-S3, the RockBLOCK
  and the peripherals. When it is told to sleep, it turns the power off. It turns the power back on when the
  sleep duration has passed or - if wake-on-motion is enabled - when the LSM6DSOX IMU pulls its INT1 pin low
  (a falling edge on the supervisor's IMU_INT1 input). The ESP32-S3 then starts again from reset.

  The LSM6DSOX is powered from the supervisor's 3.3V rail, so it keeps running while the Shield sleeps. It shares
  the supervisor's I2C bus (SDA_ISO / SCL_ISO). The ESP32-S3 reaches it at address 0x6B through the PCA9306 (U7),
  which the supervisor enables whenever it is awake.

  The LSM6DSOX "wake-up" interrupt is its motion detector: it fires when the change in acceleration (the slope
  between consecutive samples) on any axis goes above the wake-up threshold. It is routed to INT1 by the INT1_WU
  bit in MD1_CFG (5Eh). INT1 is configured active-low, push-pull and latched: it idles high and goes low on
  motion, and stays low until the wake-up status is read.

  The LSM6DSOX is configured directly over I2C: only a few registers are needed. (The espp/lsm6dso component is
  available in the Espressif Component Registry, but it depends on the espp framework.)

  The supervisor registers used here (see Firmware/STM32G030_Power_Supervisor for full details):
    * 0x00 : 16-bit (big-endian) : read-write : sleep duration in seconds (5 - 43200)
    * 0x01 : 8-bit               : read-write : wake on motion: 0x00 disabled, 0x01 enabled
    * 0x02 : 8-bit               : read-write : wake on sound: 0x00 disabled, 0x01 enabled
    * 0x05 : 8-bit               : write-only : write 0x55 to put the supervisor (and the Shield) to sleep
    * 0x07 : 16-bit (big-endian) : read-only  : firmware version (MSB major, LSB minor: 0x0100 is v1.0)
  Registers 0x00 - 0x03 are saved in the supervisor's flash memory. When a value changes, the supervisor saves it
  straight away. It cannot service I2C while the flash is busy (about 20 - 40ms), so this example waits 100ms
  after each supervisor write.

  This example:
    * Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G and RGB_B are outputs: the RGB LED is Yellow.
      (BUZZER is also an output, driven low, to keep the buzzer quiet)
    * Reads the supervisor firmware version from register 0x07
    * Disables wake-on-motion (supervisor register 0x01 = 0x00)
    * Disables the LSM6DSOX interrupts and clears its interrupt flags, so INT1 returns high
    * Reads register 0x01 back. (It also warns if wake-on-sound is still enabled, e.g. by Example14)
    * Waits for you to type any key. Then:
        * Configures the LSM6DSOX to pull INT1 low when motion is detected
        * Enables wake-on-motion (register 0x01 = 0x01). Reads it back
        * Sets the sleep duration (register 0x00) to 60 seconds. Reads it back
        * Turns the RGB LED off, and writes 0x55 to register 0x05: the supervisor turns the power off
    * If the ESP32-S3 is still running one second later, the sleep failed: it prints
      "Hey! I am still awake!" every second. (The code should never reach this point...)

  When the sleep works, the USB serial port disappears (the ESP32-S3 is powered off). Move or tap the Shield to
  wake it, or wait 60 seconds. The Shield powers up and the example runs again from the start.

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
#include "esp_io_expander_tca95xx_16bit.h"

static const char *TAG = "Example15";

#define PIN_VP_EN GPIO_NUM_4   // VP_EN : High enables the 3.3V_P peripheral power zone. 10k pull-down
#define PIN_I2C_SDA GPIO_NUM_8 // SDA - main I2C bus (TCA9555; STM32G030 supervisor and LSM6DSOX via the PCA9306 U7)
#define PIN_I2C_SCL GPIO_NUM_9 // SCL - main I2C bus

#define TCA9555_ADDRESS 0x20

#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8 // P10
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11 // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12 // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13 // P15
#define EXP_RGB_ALL ((uint32_t)(EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))

#define I2C_SPEED_HZ 100000 // 100kHz

// STM32G030 power supervisor
#define SUPERVISOR_ADDRESS 0x49
#define SUPERVISOR_TIMEOUT_MS 1000 // Allow for clock stretching while the supervisor saves a register to flash
#define FLASH_SAVE_MS 100          // Time for the supervisor to save a changed register to flash
#define SUP_REG_SLEEP_DURATION 0x00   // 16-bit: sleep duration in seconds
#define SUP_REG_WAKE_ON_MOTION 0x01   // 8-bit: 0x00 disabled, 0x01 enabled
#define SUP_REG_WAKE_ON_SOUND 0x02    // 8-bit: 0x00 disabled, 0x01 enabled
#define SUP_REG_SLEEP 0x05            // 8-bit: write SUP_SLEEP_MAGIC to sleep
#define SUP_REG_FIRMWARE_VERSION 0x07 // 16-bit: firmware version
#define SUP_SLEEP_MAGIC 0x55

#define SLEEP_DURATION_SECONDS 60 // 0x003C

// LSM6DSOX IMU - SDO/SA0 is pulled up: address 0x6B
#define IMU_ADDRESS 0x6B
#define IMU_TIMEOUT_MS 100
#define IMU_WHO_AM_I_VALUE 0x6C // LSM6DSO and LSM6DSOX

// LSM6DSOX registers (see the LSM6DSOX datasheet)
#define IMU_WHO_AM_I 0x0F
#define IMU_CTRL1_XL 0x10    // ODR_XL[3:0] FS_XL[1:0] LPF2_XL_EN 0
#define IMU_CTRL2_G 0x11     // ODR_G[3:0] FS_G[1:0] FS_125 0
#define IMU_CTRL3_C 0x12     // BOOT BDU H_LACTIVE PP_OD SIM IF_INC 0 SW_RESET
#define IMU_CTRL6_C 0x15     // TRIG_EN LVL1_EN LVL2_EN XL_HM_MODE USR_OFF_W FTYPE[2:0]
#define IMU_ALL_INT_SRC 0x1A // TIMESTAMP_ENDCOUNT 0 SLEEP_CHANGE_IA D6D_IA DOUBLE_TAP SINGLE_TAP WU_IA FF_IA
#define IMU_WAKE_UP_SRC 0x1B // 0 SLEEP_CHANGE_IA FF_IA SLEEP_STATE WU_IA X_WU Y_WU Z_WU
#define IMU_TAP_CFG0 0x56    // 0 INT_CLR_ON_READ SLEEP_STATUS_ON_INT SLOPE_FDS TAP_X_EN TAP_Y_EN TAP_Z_EN LIR
#define IMU_TAP_CFG2 0x58    // INTERRUPTS_ENABLE INACT_EN[1:0] TAP_THS_Y[4:0]
#define IMU_WAKE_UP_THS 0x5B // SINGLE_DOUBLE_TAP USR_OFF_ON_WU WK_THS[5:0]
#define IMU_WAKE_UP_DUR 0x5C // FF_DUR5 WAKE_DUR[1:0] WAKE_THS_W SLEEP_DUR[3:0]
#define IMU_MD1_CFG 0x5E     // INT1_SLEEP_CHANGE INT1_SINGLE_TAP INT1_WU INT1_FF INT1_DOUBLE_TAP INT1_6D INT1_EMB_FUNC INT1_SHUB

// LSM6DSOX register values used by this example
#define IMU_CTRL3_C_VALUE 0x64     // BDU = 1, H_LACTIVE = 1 (interrupts active low), PP_OD = 0 (push-pull), IF_INC = 1
#define IMU_CTRL1_XL_VALUE 0x30    // ODR_XL = 52Hz, FS_XL = +/-2g
#define IMU_CTRL6_C_VALUE 0x10     // XL_HM_MODE = 1: high-performance mode disabled. At 52Hz the accel is in low-power mode
#define IMU_WAKE_UP_DUR_VALUE 0x00 // WAKE_DUR = 0 (one sample is enough), WAKE_THS_W = 0: 1 LSB = FS_XL / 64
#define IMU_WAKE_THRESHOLD 0x02    // WK_THS: 2 x (2g / 64) = 62.5mg. Increase it if the Shield wakes too easily
#define IMU_TAP_CFG0_VALUE 0x41    // INT_CLR_ON_READ = 1, SLOPE_FDS = 0 (slope filter), LIR = 1 (latched)
#define IMU_TAP_CFG2_VALUE 0x80    // INTERRUPTS_ENABLE = 1: enable the basic interrupts (including wake-up)
#define IMU_MD1_CFG_VALUE 0x20     // INT1_WU = 1: route the wake-up event to INT1
#define IMU_SETTLE_MS 200          // Let the accelerometer start and the slope filter settle before clearing

static i2c_master_dev_handle_t supervisor = NULL;
static i2c_master_dev_handle_t imu = NULL;
static esp_io_expander_handle_t expander = NULL;

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

// Wait until everything printed so far has been sent to the console
static void console_flush(void)
{
    fflush(stdout);
    fsync(fileno(stdout));
}

// Read one character from the console (USB Serial/JTAG). Returns -1 if nothing has been typed
static int console_read_char(void)
{
    uint8_t c;
    if (usb_serial_jtag_ll_read_rxfifo(&c, 1) == 1)
        return c;
    return -1;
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
// Supervisor registers (address 0x49)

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

// Disable the IMU interrupts and clear the interrupt flags, so INT1 returns high (inactive).
// INT1 stays active-low (H_LACTIVE = 1): after a software reset it would be active-high, and so low when inactive.
// The accelerometer is powered down. Returns true on success
static bool imu_disable_interrupts(void)
{
    bool ok = true;
    ok &= imu_write(IMU_MD1_CFG, 0x00);  // Nothing routed to INT1
    ok &= imu_write(IMU_TAP_CFG2, 0x00); // INTERRUPTS_ENABLE = 0
    ok &= imu_write(IMU_TAP_CFG0, 0x00); // LIR = 0: not latched
    ok &= imu_write(IMU_CTRL3_C, IMU_CTRL3_C_VALUE); // INT1 active-low, push-pull
    ok &= imu_write(IMU_CTRL1_XL, 0x00); // Accelerometer power-down
    ok &= imu_write(IMU_CTRL2_G, 0x00);  // Gyroscope power-down
    uint8_t value;
    ok &= imu_read(IMU_WAKE_UP_SRC, &value); // Reading the status registers clears any latched interrupt
    ok &= imu_read(IMU_ALL_INT_SRC, &value);
    return ok;
}

// Configure the IMU wake-up (motion) interrupt on INT1. Returns true on success
static bool imu_enable_wake_up(void)
{
    bool ok = true;
    ok &= imu_write(IMU_MD1_CFG, 0x00); // Route nothing to INT1 until the configuration is complete
    ok &= imu_write(IMU_CTRL3_C, IMU_CTRL3_C_VALUE);
    ok &= imu_write(IMU_CTRL6_C, IMU_CTRL6_C_VALUE);
    ok &= imu_write(IMU_CTRL2_G, 0x00); // Gyroscope power-down: it is not needed
    ok &= imu_write(IMU_CTRL1_XL, IMU_CTRL1_XL_VALUE);
    ok &= imu_write(IMU_WAKE_UP_DUR, IMU_WAKE_UP_DUR_VALUE);
    ok &= imu_write(IMU_WAKE_UP_THS, IMU_WAKE_THRESHOLD); // SINGLE_DOUBLE_TAP = 0, USR_OFF_ON_WU = 0
    ok &= imu_write(IMU_TAP_CFG0, IMU_TAP_CFG0_VALUE);
    ok &= imu_write(IMU_TAP_CFG2, IMU_TAP_CFG2_VALUE);

    // The first samples after the accelerometer starts can look like motion. Let it settle, then clear any
    // latched wake-up before routing it to INT1, so INT1 is high (inactive) when the supervisor goes to sleep
    delay_ms(IMU_SETTLE_MS);
    uint8_t value;
    ok &= imu_read(IMU_WAKE_UP_SRC, &value);
    ok &= imu_read(IMU_ALL_INT_SRC, &value);
    ok &= imu_write(IMU_MD1_CFG, IMU_MD1_CFG_VALUE);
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

    // TCA9555: RGB_B low, RGB_R and RGB_G high - the RGB LED is Yellow. BUZZER output, driven low
    bool expander_found = (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) == ESP_OK);
    if (expander_found)
    {
        ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));
        // Note: esp_io_expander only allows the level of an output to be set, so set the direction first
        ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_BUZZER | EXP_RGB_ALL, IO_EXPANDER_OUTPUT));
        ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_BUZZER, 0));
        set_rgb(true, true, false); // Yellow
    }

    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    printf("SparkFun RockBLOCK 9604 Shield - Example15_PowerSupervisor_WakeOnMotion\n");

    if (!expander_found)
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            delay_ms(1000);
    }
    printf("TCA9555 configured. RGB LED is Yellow\n");

    // Add the power supervisor and the IMU to the I2C bus
    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = SUPERVISOR_ADDRESS,
        .scl_speed_hz = I2C_SPEED_HZ,
    };
    ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c_bus, &dev_cfg, &supervisor));
    dev_cfg.device_address = IMU_ADDRESS;
    ESP_ERROR_CHECK(i2c_master_bus_add_device(i2c_bus, &dev_cfg, &imu));

    // The supervisor firmware version
    uint16_t version = 0;
    version_result_t version_result = supervisor_read_version(&version);
    if (version_result == VERSION_KNOWN)
        printf("Supervisor firmware version: v%u.%u (0x%04X)\n", version >> 8, version & 0xFF, version);
    else if (version_result == VERSION_PRE_V1)
        printf("Supervisor firmware version: older than v1.0 (no version register)\n");
    else
        printf("Supervisor firmware version: Unknown\n");

    // Disable wake-on-motion: write 0x00 to register 0x01
    esp_err_t err = supervisor_write8(SUP_REG_WAKE_ON_MOTION, 0x00);
    if (err != ESP_OK)
        printf("Wake-on-motion write failed (%s)!\n", esp_err_to_name(err));

    // Disable the IMU interrupts and clear its interrupt flags, so INT1 returns high
    uint8_t who_am_i = 0;
    if (!imu_read(IMU_WHO_AM_I, &who_am_i) || (who_am_i != IMU_WHO_AM_I_VALUE))
    {
        printf("LSM6DSOX not detected at 0x%02X (WHO_AM_I = 0x%02X)! Freezing...\n", IMU_ADDRESS, who_am_i);
        printf("(If INT1 was high when the IMU powered up, the IMU disables I2C and only I3C is active. See README.md)\n");
        while (1)
            delay_ms(1000);
    }
    printf("LSM6DSOX detected (WHO_AM_I = 0x%02X)\n", who_am_i);
    if (imu_disable_interrupts())
        printf("LSM6DSOX interrupts disabled and cleared: INT1 is inactive\n");
    else
        printf("LSM6DSOX interrupt disable failed!\n");

    // Read register 0x01 back
    uint8_t value8;
    err = supervisor_read8(SUP_REG_WAKE_ON_MOTION, &value8);
    if (err == ESP_OK)
        printf("Wake-on-motion (register 0x01) is 0x%02X : %s\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
    else
        printf("Wake-on-motion read failed (%s)!\n", esp_err_to_name(err));

    // Wake-on-sound is saved in the supervisor's flash. Warn if it is still enabled (e.g. by Example14)
    if ((supervisor_read8(SUP_REG_WAKE_ON_SOUND, &value8) == ESP_OK) && (value8 == 0x01))
        printf("Note: wake-on-sound (register 0x02) is also enabled, so a noise will wake the Shield too\n");

    // Wait for the user to type a key
    while (console_read_char() >= 0) // Discard anything typed earlier
        ;
    printf("Type any key to enable wake-on-motion and sleep...\n");
    console_flush();
    while (console_read_char() < 0)
        delay_ms(10);
    delay_ms(100); // Discard the rest of the line (e.g. the line ending)
    while (console_read_char() >= 0)
        ;

    // Configure the IMU to pull INT1 low when motion is detected
    printf("Keep the Shield still...\n");
    console_flush();
    if (imu_enable_wake_up())
        printf("LSM6DSOX wake-up interrupt on INT1 enabled: 52Hz, threshold %u x 31.25mg = %.2fmg\n",
               IMU_WAKE_THRESHOLD, IMU_WAKE_THRESHOLD * 31.25);
    else
        printf("LSM6DSOX wake-up configuration failed!\n");

    // Enable wake-on-motion: write 0x01 to register 0x01. Read it back
    err = supervisor_write8(SUP_REG_WAKE_ON_MOTION, 0x01);
    if (err != ESP_OK)
        printf("Wake-on-motion write failed (%s)!\n", esp_err_to_name(err));
    err = supervisor_read8(SUP_REG_WAKE_ON_MOTION, &value8);
    if (err == ESP_OK)
        printf("Wake-on-motion (register 0x01) is 0x%02X : %s\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
    else
        printf("Wake-on-motion read failed (%s)!\n", esp_err_to_name(err));

    // Set the sleep duration to 60 seconds: write 0x003C to register 0x00. Read it back
    err = supervisor_write16(SUP_REG_SLEEP_DURATION, SLEEP_DURATION_SECONDS);
    if (err != ESP_OK)
        printf("Sleep duration write failed (%s)!\n", esp_err_to_name(err));
    uint16_t value16;
    err = supervisor_read16(SUP_REG_SLEEP_DURATION, &value16);
    if (err == ESP_OK)
        printf("Sleep duration (register 0x00) is 0x%04X : %u seconds\n", value16, value16);
    else
        printf("Sleep duration read failed (%s)!\n", esp_err_to_name(err));

    // Turn the RGB LED off
    set_rgb(false, false, false);

    // Print "Going to sleep..." and wait for the print to complete
    printf("Going to sleep... Move the Shield to wake it, or wait %u seconds\n", SLEEP_DURATION_SECONDS);
    console_flush();
    delay_ms(100); // Give the USB host time to collect the data

    // Tell the supervisor to sleep. It turns off the ESP32-S3's power. The write may not be acknowledged if power
    // is lost before the I2C transaction completes - the result is ignored
    (void)supervisor_write8(SUP_REG_SLEEP, SUP_SLEEP_MAGIC);

    delay_ms(1000);

    // The code should never reach this point... The ESP32-S3 should be powered off
    while (true)
    {
        printf("Hey! I am still awake!\n");
        delay_ms(1000);
    }
}
