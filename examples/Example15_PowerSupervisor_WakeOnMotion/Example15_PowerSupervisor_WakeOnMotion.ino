/*
  SparkFun RockBLOCK 9604 Shield - Example15_PowerSupervisor_WakeOnMotion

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

  Requires:
    * SparkFun Qwiic 6DoF LSM6DSO Arduino Library (the LSM6DSOX has the same register map). It is used for the I2C
      register access. The wake-up configuration is written register by register, as the library has no
      wake-up functions
      http://librarymanager/All#SparkFun_Qwiic_6DoF_LSM6DSO
    * SparkFun I2C Expander Arduino Library v1.0.3 or later (adds 16-bit PCA9555/TCA9555 support)
      http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port)
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)

  Open the Serial Monitor at 115200 baud to see the output.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <Wire.h>
#include <SparkFunLSM6DSO.h>                       // Click here to get the library: http://librarymanager/All#SparkFun_Qwiic_6DoF_LSM6DSO
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

// ESP32-S3 GPIO connections
const int VP_EN = 4;   // VP_EN : High enables the 3.3V_P peripheral power zone. 10k pull-down
const int I2C_SDA = 8; // SDA - main I2C bus (TCA9555; STM32G030 supervisor and LSM6DSOX via the PCA9306 U7)
const int I2C_SCL = 9; // SCL - main I2C bus

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_BUZZER = 8; // P10
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15

// STM32G030 power supervisor
const uint8_t SUPERVISOR_ADDRESS = 0x49;
const uint8_t SUP_REG_SLEEP_DURATION = 0x00;   // 16-bit: sleep duration in seconds
const uint8_t SUP_REG_WAKE_ON_MOTION = 0x01;   // 8-bit: 0x00 disabled, 0x01 enabled
const uint8_t SUP_REG_WAKE_ON_SOUND = 0x02;    // 8-bit: 0x00 disabled, 0x01 enabled
const uint8_t SUP_REG_SLEEP = 0x05;            // 8-bit: write SUP_SLEEP_MAGIC to sleep
const uint8_t SUP_REG_FIRMWARE_VERSION = 0x07; // 16-bit: firmware version
const uint8_t SUP_SLEEP_MAGIC = 0x55;
const unsigned long FLASH_SAVE_MS = 100; // Time for the supervisor to save a changed register to flash

const uint16_t SLEEP_DURATION_SECONDS = 60; // 0x003C

// LSM6DSOX IMU - SDO/SA0 is pulled up: address 0x6B. (The register names are defined by the SparkFun library)
const uint8_t IMU_ADDRESS = 0x6B;
const uint8_t IMU_WHO_AM_I_VALUE = 0x6C; // LSM6DSO and LSM6DSOX

// LSM6DSOX register values used by this example (see the LSM6DSOX datasheet)
const uint8_t IMU_CTRL3_C_VALUE = 0x64;   // BDU = 1, H_LACTIVE = 1 (interrupts active low), PP_OD = 0 (push-pull), IF_INC = 1
const uint8_t IMU_CTRL1_XL_VALUE = 0x30;  // ODR_XL = 52Hz, FS_XL = +/-2g
const uint8_t IMU_CTRL6_C_VALUE = 0x10;   // XL_HM_MODE = 1: high-performance mode disabled. At 52Hz the accel is in low-power mode
const uint8_t IMU_WAKE_UP_DUR_VALUE = 0x00; // WAKE_DUR = 0 (one sample is enough), WAKE_THS_W = 0: 1 LSB = FS_XL / 64
const uint8_t IMU_WAKE_THRESHOLD = 0x02;  // WK_THS: 2 x (2g / 64) = 62.5mg. Increase it if the Shield wakes too easily
const uint8_t IMU_TAP_CFG0_VALUE = 0x41;  // INT_CLR_ON_READ = 1, SLOPE_FDS = 0 (slope filter), LIR = 1 (latched)
const uint8_t IMU_TAP_CFG2_VALUE = 0x80;  // INTERRUPTS_ENABLE = 1: enable the basic interrupts (including wake-up)
const uint8_t IMU_MD1_CFG_VALUE = 0x20;   // INT1_WU = 1: route the wake-up event to INT1
const unsigned long IMU_SETTLE_MS = 200;  // Let the accelerometer start and the slope filter settle before clearing

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555
LSM6DSO imu;

// The result of reading the firmware version.
// Declared before the first function: the Arduino IDE inserts its function prototypes there, and the prototype of
// supervisorReadVersion() needs this type
typedef enum
{
  VERSION_KNOWN,  // The supervisor returned its firmware version (v1.0 or later)
  VERSION_PRE_V1, // The supervisor answered, but its firmware is older than v1.0: it has no register 0x07
  VERSION_UNKNOWN // The supervisor did not answer
} versionResult_e;

// ------------------------------------------------------------------------------------------------
// RGB LED (common cathode)

void setRGB(bool red, bool green, bool blue)
{
  io.digitalWrite(EXP_RGB_R, red ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_G, green ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_B, blue ? HIGH : LOW);
}

// ------------------------------------------------------------------------------------------------
// Supervisor registers (address 0x49)

// When registers 0x00 - 0x03 are changed, the supervisor saves them to flash straight away. The flash page erase
// takes about 20 - 40ms, and the supervisor cannot service I2C while the flash is busy: it holds SCL low (clock
// stretching) until it has finished. So, after a write, wait FLASH_SAVE_MS before the next I2C transaction.
// (The TCA9555 and the LSM6DSOX share the bus, so this applies to them too)

// Write a 16-bit value (MSB first) to a supervisor register. Then wait for the flash save.
// Returns true if the supervisor acknowledged
bool supervisorWrite16(uint8_t reg, uint16_t value)
{
  Wire.beginTransmission(SUPERVISOR_ADDRESS);
  Wire.write(reg);
  Wire.write((uint8_t)(value >> 8));
  Wire.write((uint8_t)(value & 0xFF));
  bool ok = (Wire.endTransmission() == 0);
  delay(FLASH_SAVE_MS);
  return ok;
}

// Write an 8-bit value to a supervisor register. Then wait for the flash save.
// Returns true if the supervisor acknowledged
bool supervisorWrite8(uint8_t reg, uint8_t value)
{
  Wire.beginTransmission(SUPERVISOR_ADDRESS);
  Wire.write(reg);
  Wire.write(value);
  bool ok = (Wire.endTransmission() == 0);
  delay(FLASH_SAVE_MS);
  return ok;
}

// Read 'len' bytes from a supervisor register: register write, repeated start, read. Returns true on success
bool supervisorReadRegister(uint8_t reg, uint8_t *buf, uint8_t len)
{
  Wire.beginTransmission(SUPERVISOR_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) // Repeated start
    return false;
  if (Wire.requestFrom(SUPERVISOR_ADDRESS, len) != len)
    return false;
  for (uint8_t i = 0; i < len; i++)
    buf[i] = Wire.read();
  return true;
}

// Read a 16-bit value (MSB first) from a supervisor register. Returns true on success
bool supervisorRead16(uint8_t reg, uint16_t *value)
{
  uint8_t buf[2];
  if (!supervisorReadRegister(reg, buf, 2))
    return false;
  *value = ((uint16_t)buf[0] << 8) | buf[1];
  return true;
}

// Read an 8-bit value from a supervisor register. Returns true on success
bool supervisorRead8(uint8_t reg, uint8_t *value)
{
  return supervisorReadRegister(reg, value, 1);
}

// Read the firmware version from register 0x07.
// Firmware older than v1.0 has no register 0x07: it returns a single 0x00 byte for unknown registers. It also uses
// I2C clock stretching: if the controller reads more bytes than the supervisor provides, the supervisor holds SCL
// low while it waits for data which never comes, and the bus is stuck. So read the MSB (the major version) on its
// own first: firmware v1.0 and later returns a non-zero major version. Only then read both bytes
versionResult_e supervisorReadVersion(uint16_t *version)
{
  uint8_t buf[2];
  if (!supervisorReadRegister(SUP_REG_FIRMWARE_VERSION, buf, 1)) // MSB only
    return VERSION_UNKNOWN;
  if (buf[0] == 0x00)
    return VERSION_PRE_V1; // No register 0x07
  if (buf[0] == 0xFF)
    return VERSION_UNKNOWN;
  if (!supervisorReadRegister(SUP_REG_FIRMWARE_VERSION, buf, 2)) // MSB and LSB
    return VERSION_UNKNOWN;
  *version = ((uint16_t)buf[0] << 8) | buf[1];
  return VERSION_KNOWN;
}

// ------------------------------------------------------------------------------------------------
// LSM6DSOX IMU (address 0x6B)

// Write an IMU register. Returns true on success
bool imuWrite(uint8_t reg, uint8_t value)
{
  return (imu.writeRegister(reg, value) == IMU_SUCCESS);
}

// Read an IMU register. Returns true on success
bool imuRead(uint8_t reg, uint8_t *value)
{
  return (imu.readRegister(value, reg) == IMU_SUCCESS);
}

// Disable the IMU interrupts and clear the interrupt flags, so INT1 returns high (inactive).
// INT1 stays active-low (H_LACTIVE = 1): after a software reset it would be active-high, and so low when inactive.
// The accelerometer is powered down. Returns true on success
bool imuDisableInterrupts()
{
  bool ok = true;
  ok &= imuWrite(MD1_CFG, 0x00);   // Nothing routed to INT1
  ok &= imuWrite(TAP_CFG2, 0x00);  // INTERRUPTS_ENABLE = 0
  ok &= imuWrite(TAP_CFG0, 0x00);  // LIR = 0: not latched
  ok &= imuWrite(CTRL3_C, IMU_CTRL3_C_VALUE); // INT1 active-low, push-pull
  ok &= imuWrite(CTRL1_XL, 0x00);  // Accelerometer power-down
  ok &= imuWrite(CTRL2_G, 0x00);   // Gyroscope power-down
  uint8_t value;
  ok &= imuRead(WAKE_UP_SRC, &value); // Reading the status registers clears any latched interrupt
  ok &= imuRead(ALL_INT_SRC, &value);
  return ok;
}

// Configure the IMU wake-up (motion) interrupt on INT1. Returns true on success
bool imuEnableWakeUp()
{
  bool ok = true;
  ok &= imuWrite(MD1_CFG, 0x00); // Route nothing to INT1 until the configuration is complete
  ok &= imuWrite(CTRL3_C, IMU_CTRL3_C_VALUE);
  ok &= imuWrite(CTRL6_C, IMU_CTRL6_C_VALUE);
  ok &= imuWrite(CTRL2_G, 0x00); // Gyroscope power-down: it is not needed
  ok &= imuWrite(CTRL1_XL, IMU_CTRL1_XL_VALUE);
  ok &= imuWrite(WAKE_UP_DUR, IMU_WAKE_UP_DUR_VALUE);
  ok &= imuWrite(WAKE_UP_THS, IMU_WAKE_THRESHOLD); // SINGLE_DOUBLE_TAP = 0, USR_OFF_ON_WU = 0
  ok &= imuWrite(TAP_CFG0, IMU_TAP_CFG0_VALUE);
  ok &= imuWrite(TAP_CFG2, IMU_TAP_CFG2_VALUE);

  // The first samples after the accelerometer starts can look like motion. Let it settle, then clear any
  // latched wake-up before routing it to INT1, so INT1 is high (inactive) when the supervisor goes to sleep
  delay(IMU_SETTLE_MS);
  uint8_t value;
  ok &= imuRead(WAKE_UP_SRC, &value);
  ok &= imuRead(ALL_INT_SRC, &value);
  ok &= imuWrite(MD1_CFG, IMU_MD1_CFG_VALUE);
  return ok;
}

// ------------------------------------------------------------------------------------------------

void setup()
{
  // Disable peripheral power - it is not needed
  pinMode(VP_EN, OUTPUT);
  digitalWrite(VP_EN, LOW);

  // TCA9555: RGB_B low, RGB_R and RGB_G high - the RGB LED is Yellow. BUZZER output, driven low
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setTimeOut(1000); // Allow for clock stretching while the supervisor saves a register to flash
  bool expanderFound = io.begin(TCA9555_ADDRESS, Wire);
  if (expanderFound)
  {
    io.digitalWrite(EXP_BUZZER, LOW); // Set the levels before making the pins outputs
    io.pinMode(EXP_BUZZER, OUTPUT);
    setRGB(true, true, false);
    io.pinMode(EXP_RGB_R, OUTPUT);
    io.pinMode(EXP_RGB_G, OUTPUT);
    io.pinMode(EXP_RGB_B, OUTPUT);
  }

  delay(1000); // Give the native USB serial port time to enumerate

  Serial.begin(115200);
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example15_PowerSupervisor_WakeOnMotion");

  if (!expanderFound)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("TCA9555 configured. RGB LED is Yellow");

  // The supervisor firmware version
  uint16_t version = 0;
  versionResult_e versionResult = supervisorReadVersion(&version);
  Serial.print("Supervisor firmware version: ");
  if (versionResult == VERSION_KNOWN)
    Serial.printf("v%u.%u (0x%04X)\r\n", version >> 8, version & 0xFF, version);
  else if (versionResult == VERSION_PRE_V1)
    Serial.println("older than v1.0 (no version register)");
  else
    Serial.println("Unknown");

  // Disable wake-on-motion: write 0x00 to register 0x01
  if (!supervisorWrite8(SUP_REG_WAKE_ON_MOTION, 0x00))
    Serial.println("Wake-on-motion write failed!");

  // Disable the IMU interrupts and clear its interrupt flags, so INT1 returns high
  imu.begin(IMU_ADDRESS, Wire);
  uint8_t whoAmI = 0;
  if (!imuRead(WHO_AM_I_REG, &whoAmI) || (whoAmI != IMU_WHO_AM_I_VALUE))
  {
    Serial.printf("LSM6DSOX not detected at 0x%02X (WHO_AM_I = 0x%02X)! Freezing...\r\n", IMU_ADDRESS, whoAmI);
    Serial.println("(If INT1 was high when the IMU powered up, the IMU disables I2C and only I3C is active. See README.md)");
    while (1)
      delay(1000);
  }
  Serial.printf("LSM6DSOX detected (WHO_AM_I = 0x%02X)\r\n", whoAmI);
  if (imuDisableInterrupts())
    Serial.println("LSM6DSOX interrupts disabled and cleared: INT1 is inactive");
  else
    Serial.println("LSM6DSOX interrupt disable failed!");

  // Read register 0x01 back
  uint8_t value8;
  if (supervisorRead8(SUP_REG_WAKE_ON_MOTION, &value8))
    Serial.printf("Wake-on-motion (register 0x01) is 0x%02X : %s\r\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
  else
    Serial.println("Wake-on-motion read failed!");

  // Wake-on-sound is saved in the supervisor's flash. Warn if it is still enabled (e.g. by Example14)
  if (supervisorRead8(SUP_REG_WAKE_ON_SOUND, &value8) && (value8 == 0x01))
    Serial.println("Note: wake-on-sound (register 0x02) is also enabled, so a noise will wake the Shield too");

  // Wait for the user to type a key
  while (Serial.available()) // Discard anything typed earlier
    Serial.read();
  Serial.println("Type any key (then press Enter / Send) to enable wake-on-motion and sleep...");
  while (!Serial.available())
    delay(10);
  delay(100); // Discard the key (and the line ending)
  while (Serial.available())
    Serial.read();

  // Configure the IMU to pull INT1 low when motion is detected
  Serial.println("Keep the Shield still...");
  if (imuEnableWakeUp())
    Serial.printf("LSM6DSOX wake-up interrupt on INT1 enabled: 52Hz, threshold %u x 31.25mg = %.2fmg\r\n",
                  IMU_WAKE_THRESHOLD, IMU_WAKE_THRESHOLD * 31.25);
  else
    Serial.println("LSM6DSOX wake-up configuration failed!");

  // Enable wake-on-motion: write 0x01 to register 0x01. Read it back
  if (!supervisorWrite8(SUP_REG_WAKE_ON_MOTION, 0x01))
    Serial.println("Wake-on-motion write failed!");
  if (supervisorRead8(SUP_REG_WAKE_ON_MOTION, &value8))
    Serial.printf("Wake-on-motion (register 0x01) is 0x%02X : %s\r\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
  else
    Serial.println("Wake-on-motion read failed!");

  // Set the sleep duration to 60 seconds: write 0x003C to register 0x00. Read it back
  if (!supervisorWrite16(SUP_REG_SLEEP_DURATION, SLEEP_DURATION_SECONDS))
    Serial.println("Sleep duration write failed!");
  uint16_t value16;
  if (supervisorRead16(SUP_REG_SLEEP_DURATION, &value16))
    Serial.printf("Sleep duration (register 0x00) is 0x%04X : %u seconds\r\n", value16, value16);
  else
    Serial.println("Sleep duration read failed!");

  // Turn the RGB LED off
  setRGB(false, false, false);

  // Print "Going to sleep..." and wait for the print to complete
  Serial.printf("Going to sleep... Move the Shield to wake it, or wait %u seconds\r\n", SLEEP_DURATION_SECONDS);
  Serial.flush();
  delay(100); // Give the USB host time to collect the data

  // Tell the supervisor to sleep. It turns off the ESP32-S3's power. The write may not be acknowledged if power
  // is lost before the I2C transaction completes - the result is ignored
  supervisorWrite8(SUP_REG_SLEEP, SUP_SLEEP_MAGIC);

  delay(1000);
}

void loop()
{
  // The code should never reach this point... The ESP32-S3 should be powered off
  Serial.println("Hey! I am still awake!");
  delay(1000);
}
