/*
  SparkFun RockBLOCK 9604 Shield - Example14_PowerSupervisor_WakeOnSound

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the STM32G030 Power Supervisor wake-on-sound function.

  The STM32G030 power supervisor controls the power to the rest of the Shield: the ESP32-S3, the RockBLOCK
  and the peripherals. When it is told to sleep, it turns the power off. It turns the power back on when the
  sleep duration has passed or - if wake-on-sound is enabled - when the MEMS microphone signal goes above
  the MIC threshold. The ESP32-S3 then starts again from reset.

  The supervisor is an I2C peripheral at address 0x49. It is connected to the main I2C bus (SDA GPIO8,
  SCL GPIO9) through a PCA9306 (U7), which the supervisor enables whenever it is awake.
  Its registers (see Firmware/STM32G030_Power_Supervisor for full details):
    * 0x00 : 16-bit (big-endian) : read-write : sleep duration in seconds (5 - 43200)
    * 0x02 : 8-bit               : read-write : wake on sound: 0x00 disabled, 0x01 enabled
    * 0x03 : 16-bit (big-endian) : read-write : MIC threshold (12-bit: 0 - 4095). Wake when the MIC reading is above it
    * 0x04 : 16-bit (big-endian) : read-only  : instantaneous MIC ADC reading (12-bit: 0 - 4095)
    * 0x05 : 8-bit               : write-only : write 0x55 to put the supervisor (and the Shield) to sleep
    * 0x07 : 16-bit (big-endian) : read-only  : firmware version (MSB major, LSB minor: 0x0100 is v1.0)
  Registers 0x00, 0x02 and 0x03 are saved in the supervisor's flash memory.
  To write: START, 0x49 + W, register, data bytes (MSB first), STOP
  To read : START, 0x49 + W, register, repeated START, 0x49 + R, read 1 or 2 bytes (MSB first), STOP

  This example:
    * Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G and RGB_B are outputs: the RGB LED is Cyan.
      (BUZZER is also an output, driven low, to keep the buzzer quiet)
    * Reads the supervisor firmware version from register 0x07
    * Disables wake-on-sound (register 0x02 = 0x00), in case it is still enabled from a previous run. Reads it back
    * At about 10Hz, reads the MIC level from register 0x04. Prints the instantaneous level, plus the average and
      peak levels over the previous 100 samples (about 10 seconds). Keeps sampling until you type any key
    * Then:
        * Sets the MIC threshold (register 0x03) to: average + 10 x (peak - average). Reads it back
        * Enables wake-on-sound (register 0x02 = 0x01). Reads it back
        * Sets the sleep duration (register 0x00) to 60 seconds. Reads it back
        * Turns the RGB LED off, and writes 0x55 to register 0x05: the supervisor turns the power off
    * If the ESP32-S3 is still running one second later, the sleep failed: it prints
      "Hey! I am still awake!" every second. (The code should never reach this point...)

  When the sleep works, the USB serial port disappears (the ESP32-S3 is powered off). Make a noise (clap, or tap
  the Shield) to wake it, or wait 60 seconds. The Shield powers up and the example runs again from the start.

  Note: wake-on-sound, the MIC threshold and the sleep duration are saved in the supervisor's flash memory.
  They stay set until they are changed. So this example disables wake-on-sound when it starts (e.g. after it has
  been woken by sound), and only enables it again just before it sleeps.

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
const uint8_t SUP_REG_SLEEP_DURATION = 0x00;   // 16-bit: sleep duration in seconds
const uint8_t SUP_REG_WAKE_ON_SOUND = 0x02;    // 8-bit: 0x00 disabled, 0x01 enabled
const uint8_t SUP_REG_MIC_THRESHOLD = 0x03;    // 16-bit: MIC ADC High Threshold (12-bit)
const uint8_t SUP_REG_MIC_READING = 0x04;      // 16-bit: instantaneous MIC ADC reading (12-bit)
const uint8_t SUP_REG_SLEEP = 0x05;            // 8-bit: write SUP_SLEEP_MAGIC to sleep
const uint8_t SUP_REG_FIRMWARE_VERSION = 0x07; // 16-bit: firmware version
const uint8_t SUP_SLEEP_MAGIC = 0x55;
const uint16_t MIC_MAX = 0x0FFF; // The MIC reading and threshold are 12-bit
const unsigned long FLASH_SAVE_MS = 100; // Time for the supervisor to save a changed register to flash

const uint16_t SLEEP_DURATION_SECONDS = 60; // 0x003C
const int NUM_SAMPLES = 100;                // The average and peak are over the previous 100 samples
const unsigned long SAMPLE_INTERVAL_MS = 100; // 10Hz: 100 samples is about 10 seconds
const uint32_t THRESHOLD_MULTIPLIER = 10;     // MIC threshold = average + (THRESHOLD_MULTIPLIER x (peak - average))

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

// The result of reading the firmware version.
// Declared before the first function: the Arduino IDE inserts its function prototypes there, and the prototype of
// supervisorReadVersion() needs this type
typedef enum
{
  VERSION_KNOWN,  // The supervisor returned its firmware version (v1.0 or later)
  VERSION_PRE_V1, // The supervisor answered, but its firmware is older than v1.0: it has no register 0x07
  VERSION_UNKNOWN // The supervisor did not answer
} versionResult_e;

// The MIC samples: a circular buffer of the previous NUM_SAMPLES readings
uint16_t samples[NUM_SAMPLES];
int sampleCount = 0;  // How many samples the buffer holds (up to NUM_SAMPLES)
int sampleIndex = 0;  // Where the next sample goes
uint32_t sampleSum = 0;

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
// MIC samples

// Add a sample to the circular buffer. The running sum gives the average without adding up all the samples again
void addSample(uint16_t sample)
{
  if (sampleCount == NUM_SAMPLES)
    sampleSum -= samples[sampleIndex]; // Drop the oldest sample
  else
    sampleCount++;
  samples[sampleIndex] = sample;
  sampleSum += sample;
  sampleIndex = (sampleIndex + 1) % NUM_SAMPLES;
}

// The average of the samples in the buffer (rounded)
uint16_t sampleAverage()
{
  if (sampleCount == 0)
    return 0;
  return (uint16_t)((sampleSum + (sampleCount / 2)) / sampleCount);
}

// The peak (highest) sample in the buffer
uint16_t samplePeak()
{
  uint16_t peak = 0;
  for (int i = 0; i < sampleCount; i++)
    if (samples[i] > peak)
      peak = samples[i];
  return peak;
}

// ------------------------------------------------------------------------------------------------

void setup()
{
  // Disable peripheral power - it is not needed
  pinMode(VP_EN, OUTPUT);
  digitalWrite(VP_EN, LOW);

  // TCA9555: RGB_R low, RGB_G and RGB_B high - the RGB LED is Cyan. BUZZER output, driven low
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setTimeOut(1000); // Allow for clock stretching while the supervisor saves a register to flash
  bool expanderFound = io.begin(TCA9555_ADDRESS, Wire);
  if (expanderFound)
  {
    io.digitalWrite(EXP_BUZZER, LOW); // Set the levels before making the pins outputs
    io.pinMode(EXP_BUZZER, OUTPUT);
    setRGB(false, true, true);
    io.pinMode(EXP_RGB_R, OUTPUT);
    io.pinMode(EXP_RGB_G, OUTPUT);
    io.pinMode(EXP_RGB_B, OUTPUT);
  }

  delay(1000); // Give the native USB serial port time to enumerate

  Serial.begin(115200);
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example14_PowerSupervisor_WakeOnSound");

  if (!expanderFound)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("TCA9555 configured. RGB LED is Cyan");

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

  // Disable wake-on-sound: write 0x00 to register 0x02. Read it back.
  // (It is saved in the supervisor's flash, so it is still enabled if a previous run was woken by sound)
  if (!supervisorWrite8(SUP_REG_WAKE_ON_SOUND, 0x00))
    Serial.println("Wake-on-sound write failed!");
  uint8_t value8;
  if (supervisorRead8(SUP_REG_WAKE_ON_SOUND, &value8))
    Serial.printf("Wake-on-sound (register 0x02) is 0x%02X : %s\r\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
  else
    Serial.println("Wake-on-sound read failed!");

  // Sample the MIC at about 10Hz until the user types a key
  while (Serial.available()) // Discard anything typed earlier
    Serial.read();
  Serial.println("Sampling the MIC. Type any key (then press Enter / Send) to set the threshold and sleep...");

  unsigned long lastSample = millis();
  while (!Serial.available())
  {
    uint16_t mic;
    if (supervisorRead16(SUP_REG_MIC_READING, &mic))
    {
      addSample(mic);
      Serial.printf("MIC: %4u   Average: %4u   Peak: %4u   (%d samples)\r\n", mic, sampleAverage(), samplePeak(),
                    sampleCount);
    }
    else
    {
      Serial.println("MIC read failed!");
    }

    while ((millis() - lastSample) < SAMPLE_INTERVAL_MS) // Wait for the next sample time: about 10Hz
      delay(1);
    lastSample += SAMPLE_INTERVAL_MS;
  }
  while (Serial.available()) // Discard the key (and the line ending)
    Serial.read();

  if (sampleCount == 0)
  {
    Serial.println("No MIC samples! Please check the supervisor. Freezing...");
    while (1)
      delay(1000);
  }

  // The MIC threshold: the average plus ten times the difference between the peak and the average.
  // E.g. average 1000 and peak 1100 gives 2000. Limited to 12 bits (0x0FFF)
  uint16_t average = sampleAverage();
  uint16_t peak = samplePeak();
  uint32_t threshold = (uint32_t)average + (THRESHOLD_MULTIPLIER * (uint32_t)(peak - average));
  if (threshold > MIC_MAX)
    threshold = MIC_MAX;
  Serial.printf("Average: %u   Peak: %u   Threshold: %u + (%lu x (%u - %u)) = %lu\r\n", average, peak, average,
                (unsigned long)THRESHOLD_MULTIPLIER, peak, average, (unsigned long)threshold);

  // Set the MIC threshold: register 0x03. Read it back
  if (!supervisorWrite16(SUP_REG_MIC_THRESHOLD, (uint16_t)threshold))
    Serial.println("MIC threshold write failed!");
  uint16_t value16;
  if (supervisorRead16(SUP_REG_MIC_THRESHOLD, &value16))
    Serial.printf("MIC threshold (register 0x03) is 0x%04X : %u\r\n", value16, value16);
  else
    Serial.println("MIC threshold read failed!");

  // Enable wake-on-sound: write 0x01 to register 0x02. Read it back
  if (!supervisorWrite8(SUP_REG_WAKE_ON_SOUND, 0x01))
    Serial.println("Wake-on-sound write failed!");
  if (supervisorRead8(SUP_REG_WAKE_ON_SOUND, &value8))
    Serial.printf("Wake-on-sound (register 0x02) is 0x%02X : %s\r\n", value8, (value8 == 0x01) ? "enabled" : "disabled");
  else
    Serial.println("Wake-on-sound read failed!");

  // Set the sleep duration to 60 seconds: write 0x003C to register 0x00. Read it back
  if (!supervisorWrite16(SUP_REG_SLEEP_DURATION, SLEEP_DURATION_SECONDS))
    Serial.println("Sleep duration write failed!");
  if (supervisorRead16(SUP_REG_SLEEP_DURATION, &value16))
    Serial.printf("Sleep duration (register 0x00) is 0x%04X : %u seconds\r\n", value16, value16);
  else
    Serial.println("Sleep duration read failed!");

  // Turn the RGB LED off
  setRGB(false, false, false);

  // Print "Going to sleep..." and wait for the print to complete
  Serial.printf("Going to sleep... Make a noise to wake the Shield, or wait %u seconds\r\n", SLEEP_DURATION_SECONDS);
  Serial.flush();
  delay(100); // Give the USB host time to collect the data

  // Tell the supervisor to sleep. The supervisor saves the register values to flash, then turns off the ESP32-S3's
  // power. The write may not be acknowledged if power is lost before the I2C transaction completes - the result
  // is ignored
  supervisorWrite8(SUP_REG_SLEEP, SUP_SLEEP_MAGIC);

  delay(1000);
}

void loop()
{
  // The code should never reach this point... The ESP32-S3 should be powered off
  Serial.println("Hey! I am still awake!");
  delay(1000);
}
