/*
  SparkFun RockBLOCK 9604 Shield - Example12_PowerSupervisor_Sleep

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
  Re-open the Serial Monitor to see the output again.

  Note: the example runs again after every wake, so the ESP32-S3 is only awake for about 11 seconds at a
  time: it sleeps, wakes, and sleeps again. To upload different code, either upload during the awake window,
  or hold the BOOT button and press RESET to enter download mode. The sleep command is never sent in
  download mode, so the power stays on.

  Requires:
    * SparkFun Qwiic 6DoF LSM6DSO Arduino Library (the LSM6DSOX has the same register map). It is used for the I2C
      register access to the LSM6DSOX IMU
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
const uint8_t SUP_REG_MIC_READING = 0x04;      // 16-bit: instantaneous MIC ADC reading
const uint8_t SUP_REG_SLEEP = 0x05;            // 8-bit: write SUP_SLEEP_MAGIC to sleep
const uint8_t SUP_REG_FIRMWARE_VERSION = 0x07; // 16-bit: firmware version
const uint8_t SUP_SLEEP_MAGIC = 0x55;

const uint16_t SLEEP_DURATION_SECONDS = 10; // 0x000A
const int MIC_READINGS = 10;                // Read the MIC once per second for 10 seconds
const unsigned long FLASH_SAVE_MS = 100;    // Time for the supervisor to save a changed register to flash

// LSM6DSOX IMU - SDO/SA0 is pulled up: address 0x6B. (The register names are defined by the SparkFun library)
const uint8_t IMU_ADDRESS = 0x6B;
const uint8_t IMU_WHO_AM_I_VALUE = 0x6C; // LSM6DSO and LSM6DSOX
const uint8_t IMU_MD2_CFG = 0x5F;        // MD2_CFG (5Fh): the INT2 routing register
const uint8_t IMU_CTRL3_C_VALUE = 0x64;  // BDU = 1, H_LACTIVE = 1 (interrupts active low), PP_OD = 0 (push-pull), IF_INC = 1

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

// Turn the RGB LED (common cathode) White (all on) or off
void setRGBWhite(bool on)
{
  io.digitalWrite(EXP_RGB_R, on ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_G, on ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_B, on ? HIGH : LOW);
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
bool imuLowPower()
{
  bool ok = true;
  ok &= imuWrite(MD1_CFG, 0x00);              // Nothing routed to INT1
  ok &= imuWrite(IMU_MD2_CFG, 0x00);          // Nothing routed to INT2
  ok &= imuWrite(TAP_CFG2, 0x00);             // INTERRUPTS_ENABLE = 0
  ok &= imuWrite(TAP_CFG0, 0x00);             // LIR = 0: not latched
  ok &= imuWrite(CTRL3_C, IMU_CTRL3_C_VALUE); // INT1 active-low, push-pull
  ok &= imuWrite(CTRL1_XL, 0x00);             // Accelerometer power-down
  ok &= imuWrite(CTRL2_G, 0x00);              // Gyroscope power-down
  uint8_t value;
  ok &= imuRead(WAKE_UP_SRC, &value); // Reading the status registers clears any latched interrupt
  ok &= imuRead(ALL_INT_SRC, &value);
  return ok;
}

// ------------------------------------------------------------------------------------------------

void setup()
{
  // Disable peripheral power - it is not needed
  pinMode(VP_EN, OUTPUT);
  digitalWrite(VP_EN, LOW);

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example12_PowerSupervisor_Sleep");

  // TCA9555: RGB_R, RGB_G and RGB_B outputs, driven high - the RGB LED is White. BUZZER output, driven low
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setTimeOut(1000); // Allow for clock stretching while the supervisor saves a register to flash
  if (io.begin(TCA9555_ADDRESS, Wire) == false)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  io.digitalWrite(EXP_BUZZER, LOW); // Set the levels before making the pins outputs
  io.pinMode(EXP_BUZZER, OUTPUT);
  setRGBWhite(true);
  io.pinMode(EXP_RGB_R, OUTPUT);
  io.pinMode(EXP_RGB_G, OUTPUT);
  io.pinMode(EXP_RGB_B, OUTPUT);
  Serial.println("TCA9555 configured. RGB LED is White");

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

  // Disable wake-on-motion: write 0x00 to register 0x01. Read it back
  if (!supervisorWrite8(SUP_REG_WAKE_ON_MOTION, 0x00))
    Serial.println("Wake-on-motion write failed!");
  uint8_t value8;
  if (supervisorRead8(SUP_REG_WAKE_ON_MOTION, &value8))
    Serial.printf("Wake-on-motion (register 0x01) is 0x%02X : %s\r\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
  else
    Serial.println("Wake-on-motion read failed!");

  // Disable wake-on-sound: write 0x00 to register 0x02. Read it back
  if (!supervisorWrite8(SUP_REG_WAKE_ON_SOUND, 0x00))
    Serial.println("Wake-on-sound write failed!");
  if (supervisorRead8(SUP_REG_WAKE_ON_SOUND, &value8))
    Serial.printf("Wake-on-sound (register 0x02) is 0x%02X : %s\r\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
  else
    Serial.println("Wake-on-sound read failed!");

  // Put the LSM6DSOX IMU into its lowest power state, so it draws as little current as possible while the Shield sleeps
  imu.begin(IMU_ADDRESS, Wire);
  uint8_t whoAmI = 0;
  if (imuRead(WHO_AM_I_REG, &whoAmI) && (whoAmI == IMU_WHO_AM_I_VALUE))
  {
    Serial.printf("LSM6DSOX detected (WHO_AM_I = 0x%02X)\r\n", whoAmI);
    if (imuLowPower())
      Serial.println("LSM6DSOX in power-down mode: accelerometer and gyroscope off, interrupts disabled");
    else
      Serial.println("LSM6DSOX power-down failed!");
  }
  else
  {
    Serial.printf("LSM6DSOX not detected at 0x%02X (WHO_AM_I = 0x%02X)! It may draw more current during sleep\r\n", IMU_ADDRESS, whoAmI);
    Serial.println("(If INT1 was high when the IMU powered up, the IMU disables I2C and only I3C is active. See README.md)");
  }

  // Set the sleep duration: write 0x000A to supervisor register 0x00
  if (supervisorWrite16(SUP_REG_SLEEP_DURATION, SLEEP_DURATION_SECONDS))
    Serial.printf("Sleep duration write (register 0x00 = 0x%04X) succeeded\r\n", SLEEP_DURATION_SECONDS);
  else
    Serial.println("Sleep duration write failed! Is the supervisor awake and is I2C_ISO high?");

  // Confirm the sleep duration: read register 0x00
  uint16_t duration;
  if (supervisorRead16(SUP_REG_SLEEP_DURATION, &duration))
    Serial.printf("Sleep duration (register 0x00) is 0x%04X : %u seconds\r\n", duration, duration);
  else
    Serial.println("Sleep duration read failed!");

  // Every second for 10 seconds: read the MIC ADC value from register 0x04
  for (int i = 1; i <= MIC_READINGS; i++)
  {
    delay(1000);
    uint16_t mic;
    if (supervisorRead16(SUP_REG_MIC_READING, &mic))
      Serial.printf("MIC (register 0x04): %u\r\n", mic);
    else
      Serial.println("MIC read failed!");
  }

  // Turn the RGB LED off
  setRGBWhite(false);

  // Print "Going to sleep..." and wait for the print to complete
  Serial.println("Going to sleep...");
  Serial.flush();
  delay(100); // Give the USB host time to collect the data

  // Tell the supervisor to sleep (for the 10 seconds configured in register 0x00).
  // The supervisor turns off the ESP32-S3's power. The write may not be acknowledged if power is lost
  // before the I2C transaction completes - the result is ignored
  supervisorWrite8(SUP_REG_SLEEP, SUP_SLEEP_MAGIC);

  delay(1000);
}

void loop()
{
  // The code should never reach this point... The ESP32-S3 should be powered off
  Serial.println("Hey! I am still awake!");
  delay(1000);
}
