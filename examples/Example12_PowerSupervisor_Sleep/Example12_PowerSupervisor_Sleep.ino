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
    * 0x04 : 16-bit (big-endian) : read-only  : instantaneous MIC ADC reading (12-bit: 0 - 4095)
    * 0x05 : 8-bit               : write-only : write 0x55 to put the supervisor (and the Shield) to sleep
  To write: START, 0x49 + W, register, data bytes (MSB first), STOP
  To read : START, 0x49 + W, register, repeated START, 0x49 + R, read 1 or 2 bytes (MSB first), STOP

  This example:
    * Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G and RGB_B are outputs, driven high:
      the RGB LED is White while the ESP32-S3 is awake. (BUZZER is also an output, driven low, to keep the
      buzzer quiet)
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
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

// ESP32-S3 GPIO connections
const int VP_EN = 4;   // VP_EN : High enables the 3.3V_P peripheral power zone. 10k pull-down
const int I2C_SDA = 8; // SDA - main I2C bus (TCA9555; STM32G030 supervisor via the PCA9306 U7)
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
const uint8_t SUP_REG_SLEEP_DURATION = 0x00; // 16-bit: sleep duration in seconds
const uint8_t SUP_REG_MIC_READING = 0x04;    // 16-bit: instantaneous MIC ADC reading
const uint8_t SUP_REG_SLEEP = 0x05;          // 8-bit: write SUP_SLEEP_MAGIC to sleep
const uint8_t SUP_SLEEP_MAGIC = 0x55;

const uint16_t SLEEP_DURATION_SECONDS = 10; // 0x000A
const int MIC_READINGS = 10;                // Read the MIC once per second for 10 seconds
const unsigned long FLASH_SAVE_MS = 100;    // Time for the supervisor to save a changed register to flash

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

// When registers 0x00 - 0x03 are changed, the supervisor saves them to flash straight away. The flash page erase
// takes about 20 - 40ms, and the supervisor cannot service I2C while the flash is busy: it holds SCL low (clock
// stretching) until it has finished. So, after a write, wait FLASH_SAVE_MS before the next I2C transaction.
// (The TCA9555 shares the bus, so this applies to it too)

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

// Read a 16-bit value (MSB first) from a supervisor register. Returns true on success
bool supervisorRead16(uint8_t reg, uint16_t *value)
{
  Wire.beginTransmission(SUPERVISOR_ADDRESS);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) // Repeated start
    return false;
  if (Wire.requestFrom(SUPERVISOR_ADDRESS, (uint8_t)2) != 2)
    return false;
  uint16_t msb = Wire.read();
  uint16_t lsb = Wire.read();
  *value = (msb << 8) | lsb;
  return true;
}

// Turn the RGB LED (common cathode) White (all on) or off
void setRGBWhite(bool on)
{
  io.digitalWrite(EXP_RGB_R, on ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_G, on ? HIGH : LOW);
  io.digitalWrite(EXP_RGB_B, on ? HIGH : LOW);
}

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
