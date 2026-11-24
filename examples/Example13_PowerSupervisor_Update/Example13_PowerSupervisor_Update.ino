/*
  SparkFun RockBLOCK 9604 Shield - Example13_PowerSupervisor_Update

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

  Requires:
    * SparkFun I2C Expander Arduino Library v1.0.3 or later (adds 16-bit PCA9555/TCA9555 support)
      http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port)
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)

  Open the Serial Monitor at 115200 baud to see the output and to type y.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <Wire.h>
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
#include "Firmware_bin.h"                          // The new supervisor firmware: FIRMWARE_BIN, FIRMWARE_BIN_SIZE, FIRMWARE_BIN_VERSION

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

// STM32G030 power supervisor - running the supervisor firmware
const uint8_t SUPERVISOR_ADDRESS = 0x49;
const uint8_t SUP_REG_UPDATE = 0x06;           // 8-bit: write SUP_UPDATE_MAGIC to vector to the bootloader
const uint8_t SUP_REG_FIRMWARE_VERSION = 0x07; // 16-bit: firmware version
const uint8_t SUP_UPDATE_MAGIC = 0x66;

// STM32G030 system memory bootloader (AN2606 / AN4221)
const uint8_t BOOTLOADER_ADDRESS = 0x56;
const uint8_t BL_ACK = 0x79;
const uint8_t BL_NACK = 0x1F;
const uint8_t BL_BUSY = 0x76;
const uint8_t BL_CMD_GET_VERSION = 0x01;
const uint8_t BL_CMD_GET_ID = 0x02;
const uint8_t BL_CMD_READ_MEMORY = 0x11;
const uint8_t BL_CMD_GO = 0x21;
const uint8_t BL_CMD_NS_WRITE_MEMORY = 0x32; // No-Stretch Write Memory
const uint8_t BL_CMD_NS_ERASE = 0x45;        // No-Stretch Erase
const uint16_t STM32G030_PID = 0x466;        // Product ID of the STM32G030 / G031 / G041

const unsigned long BL_ACK_TIMEOUT_MS = 1000;    // Most commands
const unsigned long BL_ERASE_TIMEOUT_MS = 10000; // The page erase. (About 22ms per page, typical)

// STM32G030 flash
const uint32_t FLASH_START = 0x08000000;
const uint32_t FLASH_PAGE_SIZE = 2048;
const uint32_t FLASH_SETTINGS_PAGE = 15; // The last page holds the supervisor register values. Do not erase it

// Bytes per Write Memory / Read Memory command. The bootloader allows up to 256, but the arduino-esp32 Wire
// buffer is 128 bytes, and a write frame is the count byte + the data + the checksum. Must be a multiple of 8
const uint32_t CHUNK_SIZE = 64;

// The firmware size, padded with 0xFF to a multiple of 8 bytes (the STM32G0 programs 8-byte double-words)
const uint32_t PADDED_SIZE = (FIRMWARE_BIN_SIZE + 7) & ~7UL;
const uint32_t PAGES_TO_ERASE = (PADDED_SIZE + FLASH_PAGE_SIZE - 1) / FLASH_PAGE_SIZE;

static_assert(PAGES_TO_ERASE <= FLASH_SETTINGS_PAGE, "The firmware is too large: it would overwrite the settings page");

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

uint8_t lastResponse = 0; // The last byte read by bootloaderWaitAck - for the error messages

// The result of reading the firmware version.
// Declared before the first function: the Arduino IDE inserts its function prototypes there, and the prototype of
// supervisorReadVersion() needs this type
typedef enum
{
  VERSION_KNOWN,  // The supervisor returned its firmware version (v1.0 or later)
  VERSION_PRE_V1, // The supervisor answered, but its firmware is older than v1.0: it has no register 0x07
  VERSION_UNKNOWN // The supervisor did not answer at 0x49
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
// Supervisor firmware (address 0x49)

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

// Write 0x66 to register 0x06: vector to the bootloader. Returns true if the supervisor acknowledged
bool supervisorEnterBootloader()
{
  Wire.beginTransmission(SUPERVISOR_ADDRESS);
  Wire.write(SUP_REG_UPDATE);
  Wire.write(SUP_UPDATE_MAGIC);
  return (Wire.endTransmission() == 0);
}

// Print why an I2C transfer failed, and the SDA / SCL levels. Then recover the I2C bus: release the pins, clock SCL
// (up to 9 pulses) until SDA is released, send a STOP and restart Wire
void i2cRecover(const char *what)
{
  Wire.end();
  pinMode(I2C_SDA, INPUT_PULLUP);
  pinMode(I2C_SCL, INPUT_PULLUP);
  Serial.printf("%s failed. SDA (GPIO%d) = %d, SCL (GPIO%d) = %d\r\n", what, I2C_SDA, digitalRead(I2C_SDA), I2C_SCL,
                digitalRead(I2C_SCL));
  for (int i = 0; (i < 9) && (digitalRead(I2C_SDA) == LOW); i++)
  {
    digitalWrite(I2C_SCL, LOW);
    pinMode(I2C_SCL, OUTPUT_OPEN_DRAIN); // SCL low
    delayMicroseconds(5);
    pinMode(I2C_SCL, INPUT_PULLUP); // SCL released
    delayMicroseconds(5);
  }
  // STOP: SDA goes high while SCL is high
  digitalWrite(I2C_SDA, LOW);
  pinMode(I2C_SDA, OUTPUT_OPEN_DRAIN); // SDA low
  delayMicroseconds(5);
  pinMode(I2C_SDA, INPUT_PULLUP); // SDA released
  delayMicroseconds(5);
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000); // 100kHz
  Wire.setTimeOut(1000); // Allow for clock stretching by the bootloader
}

// ------------------------------------------------------------------------------------------------
// Bootloader (address 0x56) - AN4221

// Send one frame to the bootloader
bool bootloaderSend(const uint8_t *buf, size_t len)
{
  Wire.beginTransmission(BOOTLOADER_ADDRESS);
  Wire.write(buf, len);
  return (Wire.endTransmission() == 0);
}

// Wait for ACK (true) or NACK (false). BUSY (No-Stretch commands) means "still working": keep reading
bool bootloaderWaitAck(unsigned long timeoutMs)
{
  unsigned long start = millis();
  lastResponse = 0;
  while ((millis() - start) < timeoutMs)
  {
    if (Wire.requestFrom(BOOTLOADER_ADDRESS, (uint8_t)1) == 1)
    {
      lastResponse = Wire.read();
      if (lastResponse == BL_ACK)
        return true;
      if (lastResponse == BL_NACK)
        return false;
      // BL_BUSY (or anything else): try again
    }
    delay(1);
  }
  return false; // Timeout
}

// Send a command: the command code followed by its complement. Then wait for ACK
bool bootloaderCommand(uint8_t cmd)
{
  uint8_t frame[2] = {cmd, (uint8_t)(cmd ^ 0xFF)};
  if (!bootloaderSend(frame, sizeof(frame)))
    return false;
  return bootloaderWaitAck(BL_ACK_TIMEOUT_MS);
}

// Send a 4-byte address (MSB first) plus its checksum (XOR of the four bytes). Then wait for ACK
bool bootloaderSendAddress(uint32_t address)
{
  uint8_t frame[5];
  frame[0] = address >> 24;
  frame[1] = address >> 16;
  frame[2] = address >> 8;
  frame[3] = address;
  frame[4] = frame[0] ^ frame[1] ^ frame[2] ^ frame[3];
  if (!bootloaderSend(frame, sizeof(frame)))
    return false;
  return bootloaderWaitAck(BL_ACK_TIMEOUT_MS);
}

// Get Version (0x01): returns the bootloader I2C protocol version, e.g. 0x12 is v1.2.
// The bootloader is not probed first: an address-only transfer (no command byte) is not part of the AN4221 protocol,
// and the bootloader may hold SCL low after one. So send the command straight away
bool bootloaderGetVersion(uint8_t *version)
{
  if (!bootloaderCommand(BL_CMD_GET_VERSION))
    return false;
  if (Wire.requestFrom(BOOTLOADER_ADDRESS, (uint8_t)1) != 1)
    return false;
  *version = Wire.read();
  return bootloaderWaitAck(BL_ACK_TIMEOUT_MS);
}

// Get ID (0x02): returns the product ID. The bootloader sends N (the number of bytes - 1: 1) then the two PID bytes
bool bootloaderGetID(uint16_t *pid)
{
  if (!bootloaderCommand(BL_CMD_GET_ID))
    return false;
  if (Wire.requestFrom(BOOTLOADER_ADDRESS, (uint8_t)3) != 3)
    return false;
  uint8_t n = Wire.read();
  uint16_t msb = Wire.read();
  uint16_t lsb = Wire.read();
  if (n != 1)
    return false;
  *pid = (msb << 8) | lsb;
  return bootloaderWaitAck(BL_ACK_TIMEOUT_MS);
}

// No-Stretch Erase (0x45): erase pages 0 to (numPages - 1).
// Frame 1: the number of pages - 1 (2 bytes, MSB first) + checksum. Frame 2: the page numbers (2 bytes each, MSB first) + checksum
bool bootloaderErasePages(uint16_t numPages)
{
  if (!bootloaderCommand(BL_CMD_NS_ERASE))
    return false;

  uint8_t countFrame[3];
  countFrame[0] = (numPages - 1) >> 8;
  countFrame[1] = (numPages - 1) & 0xFF;
  countFrame[2] = countFrame[0] ^ countFrame[1];
  if (!bootloaderSend(countFrame, sizeof(countFrame)) || !bootloaderWaitAck(BL_ACK_TIMEOUT_MS))
    return false;

  uint8_t pageFrame[2 * FLASH_SETTINGS_PAGE + 1];
  uint8_t checksum = 0;
  size_t len = 0;
  for (uint16_t page = 0; page < numPages; page++)
  {
    pageFrame[len++] = page >> 8;
    pageFrame[len++] = page & 0xFF;
    checksum ^= (page >> 8) ^ (page & 0xFF);
  }
  pageFrame[len++] = checksum;
  if (!bootloaderSend(pageFrame, len))
    return false;
  return bootloaderWaitAck(BL_ERASE_TIMEOUT_MS); // BUSY until the erase is complete
}

// No-Stretch Write Memory (0x32): write len (1 - 256, multiple of 8) bytes at address (8-byte aligned).
// Frame: N (len - 1), the data, checksum (XOR of N and the data)
bool bootloaderWriteMemory(uint32_t address, const uint8_t *data, uint32_t len)
{
  if (!bootloaderCommand(BL_CMD_NS_WRITE_MEMORY) || !bootloaderSendAddress(address))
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
  if (!bootloaderSend(frame, len + 2))
    return false;
  return bootloaderWaitAck(BL_ACK_TIMEOUT_MS); // BUSY until the data has been programmed
}

// Read Memory (0x11): read len (1 - 256) bytes from address. Frame: N (len - 1) + its complement
bool bootloaderReadMemory(uint32_t address, uint8_t *data, uint32_t len)
{
  if (!bootloaderCommand(BL_CMD_READ_MEMORY) || !bootloaderSendAddress(address))
    return false;

  uint8_t frame[2] = {(uint8_t)(len - 1), (uint8_t)((len - 1) ^ 0xFF)};
  if (!bootloaderSend(frame, sizeof(frame)) || !bootloaderWaitAck(BL_ACK_TIMEOUT_MS))
    return false;

  if (Wire.requestFrom(BOOTLOADER_ADDRESS, (uint8_t)len) != len)
    return false;
  for (uint32_t i = 0; i < len; i++)
    data[i] = Wire.read();
  return true;
}

// Go (0x21): the bootloader jumps to the reset handler of the code at address
bool bootloaderGo(uint32_t address)
{
  return bootloaderCommand(BL_CMD_GO) && bootloaderSendAddress(address);
}

// Copy part of the padded firmware into buf. The bytes after the end of FIRMWARE_BIN are 0xFF
void getFirmwareChunk(uint32_t offset, uint8_t *buf, uint32_t len)
{
  for (uint32_t i = 0; i < len; i++)
    buf[i] = ((offset + i) < FIRMWARE_BIN_SIZE) ? FIRMWARE_BIN[offset + i] : 0xFF;
}

// ------------------------------------------------------------------------------------------------
// Console

// Ask the user to confirm. Returns true if they typed y or Y
bool confirm(const char *question)
{
  while (Serial.available()) // Discard anything typed earlier
    Serial.read();

  Serial.println(question);
  Serial.println("Type y or Y (then press Enter / Send) to continue. Type anything else to cancel.");

  while (!Serial.available())
    delay(10);
  char c = Serial.read();

  delay(100); // Discard the rest of the line (e.g. the line ending)
  while (Serial.available())
    Serial.read();

  return ((c == 'y') || (c == 'Y'));
}

// Print a version (MSB major, LSB minor) as vM.m
void printVersion(uint16_t version)
{
  Serial.printf("v%u.%u (0x%04X)", version >> 8, version & 0xFF, version);
}

// ------------------------------------------------------------------------------------------------
// The update. Returns true on success. Prints progress and error messages

bool updateFirmware(bool alreadyInBootloader)
{
  if (!alreadyInBootloader)
  {
    Serial.println("Instructing the supervisor to vector to its bootloader (register 0x06 = 0x66)...");
    if (!supervisorEnterBootloader())
    {
      Serial.println("Error: the supervisor did not acknowledge the write");
      return false;
    }
  }

  // Wait for the bootloader to start: try Get Version until it answers.
  // After a failed attempt, print the SDA / SCL levels and recover the I2C bus, so a stuck bus does not stop the next attempt
  Serial.println("Waiting for the bootloader (I2C address 0x56)...");
  uint8_t blVersion = 0;
  bool found = false;
  if (!alreadyInBootloader)
    delay(500); // Give the supervisor time to vector to its bootloader and configure its I2C
  for (int attempt = 0; (attempt < 10) && !found; attempt++)
  {
    if (attempt > 0)
      delay(200);
    found = bootloaderGetVersion(&blVersion);
    if (!found)
    {
      Serial.printf("Attempt %d: ", attempt + 1);
      i2cRecover("Get Version");
    }
  }
  if (!found)
  {
    Serial.println("Error: the bootloader did not respond to Get Version");
    return false;
  }
  Serial.printf("Bootloader I2C protocol version (Get Version): v%u.%u (0x%02X)\r\n", blVersion >> 4, blVersion & 0x0F, blVersion);

  uint16_t pid;
  if (!bootloaderGetID(&pid))
  {
    Serial.printf("Error: Get ID failed (response 0x%02X)\r\n", lastResponse);
    return false;
  }
  Serial.printf("Product ID (Get ID): 0x%03X%s\r\n", pid, (pid == STM32G030_PID) ? " (STM32G030 / G031 / G041)" : "");
  if (pid != STM32G030_PID)
  {
    Serial.println("Error: this is not an STM32G030. The update has not been started");
    return false;
  }

  // Erase the pages which will hold the firmware. The settings page is not erased
  Serial.printf("Erasing %lu pages (0x%08lX - 0x%08lX)...\r\n", (unsigned long)PAGES_TO_ERASE, (unsigned long)FLASH_START,
                (unsigned long)(FLASH_START + (PAGES_TO_ERASE * FLASH_PAGE_SIZE) - 1));
  unsigned long start = millis();
  if (!bootloaderErasePages(PAGES_TO_ERASE))
  {
    Serial.printf("Error: erase failed (response 0x%02X)\r\n", lastResponse);
    return false;
  }
  Serial.printf("Erase complete (%lu ms)\r\n", millis() - start);

  // Write the firmware
  Serial.printf("Writing %lu bytes...\r\n", (unsigned long)PADDED_SIZE);
  start = millis();
  uint8_t chunk[CHUNK_SIZE];
  for (uint32_t offset = 0; offset < PADDED_SIZE; offset += CHUNK_SIZE)
  {
    uint32_t len = min(CHUNK_SIZE, PADDED_SIZE - offset);
    getFirmwareChunk(offset, chunk, len);
    if (!bootloaderWriteMemory(FLASH_START + offset, chunk, len))
    {
      Serial.printf("Error: write failed at 0x%08lX (response 0x%02X)\r\n", (unsigned long)(FLASH_START + offset), lastResponse);
      return false;
    }
    if ((((offset + len) % 4096) == 0) || ((offset + len) == PADDED_SIZE)) // Progress every 4kB
      Serial.printf("  Written %5lu / %lu bytes (%3lu%%)\r\n", (unsigned long)(offset + len), (unsigned long)PADDED_SIZE,
                    (unsigned long)(((offset + len) * 100) / PADDED_SIZE));
  }
  Serial.printf("Write complete (%lu ms)\r\n", millis() - start);

  // Verify: read the firmware back and compare
  Serial.println("Verifying...");
  start = millis();
  uint8_t readBack[CHUNK_SIZE];
  for (uint32_t offset = 0; offset < PADDED_SIZE; offset += CHUNK_SIZE)
  {
    uint32_t len = min(CHUNK_SIZE, PADDED_SIZE - offset);
    getFirmwareChunk(offset, chunk, len);
    if (!bootloaderReadMemory(FLASH_START + offset, readBack, len))
    {
      Serial.printf("Error: read failed at 0x%08lX (response 0x%02X)\r\n", (unsigned long)(FLASH_START + offset), lastResponse);
      return false;
    }
    for (uint32_t i = 0; i < len; i++)
    {
      if (readBack[i] != chunk[i])
      {
        Serial.printf("Error: verify failed at 0x%08lX: read 0x%02X, expected 0x%02X\r\n", (unsigned long)(FLASH_START + offset + i),
                      readBack[i], chunk[i]);
        return false;
      }
    }
  }
  Serial.printf("Verify complete (%lu ms)\r\n", millis() - start);

  return true;
}

// ------------------------------------------------------------------------------------------------

void setup()
{
  // Disable peripheral power - it is not needed
  pinMode(VP_EN, OUTPUT);
  digitalWrite(VP_EN, LOW);

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example13_PowerSupervisor_Update");

  // TCA9555: RGB_R, RGB_G and RGB_B outputs - the RGB LED is Blue. BUZZER output, driven low
  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(100000);   // 100kHz
  Wire.setTimeOut(1000);   // Allow for clock stretching by the bootloader
  if (io.begin(TCA9555_ADDRESS, Wire) == false)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  io.digitalWrite(EXP_BUZZER, LOW); // Set the levels before making the pins outputs
  io.pinMode(EXP_BUZZER, OUTPUT);
  setRGB(false, false, true);
  io.pinMode(EXP_RGB_R, OUTPUT);
  io.pinMode(EXP_RGB_G, OUTPUT);
  io.pinMode(EXP_RGB_B, OUTPUT);
  Serial.println("TCA9555 configured. RGB LED is Blue");

  // The current firmware version
  uint16_t currentVersion = 0;
  versionResult_e versionResult = supervisorReadVersion(&currentVersion);
  bool alreadyInBootloader = false;
  Serial.print("Current supervisor firmware version: ");
  if (versionResult == VERSION_KNOWN)
    printVersion(currentVersion);
  else if (versionResult == VERSION_PRE_V1)
    Serial.print("older than v1.0 (no version register)");
  else
    Serial.print("Unknown");
  Serial.println();

  if (versionResult == VERSION_UNKNOWN)
  {
    // Is the supervisor already in its bootloader? (E.g. a previous update failed)
    uint8_t blVersion;
    if (bootloaderGetVersion(&blVersion))
    {
      alreadyInBootloader = true;
      Serial.println("The supervisor is already in its bootloader (address 0x56). A previous update may have failed");
    }
    else
    {
      i2cRecover("Get Version"); // Clears the bus if the bootloader did not answer
      Serial.println("Warning: the supervisor did not respond at 0x49 or at 0x56");
    }
  }

  Serial.print("New supervisor firmware version (Firmware_bin.h): ");
  printVersion(FIRMWARE_BIN_VERSION);
  Serial.printf(", %lu bytes\r\n", (unsigned long)FIRMWARE_BIN_SIZE);

  // Ask the user to confirm the update. If the current version is unknown, ask twice
  bool confirmed = confirm("Update the power supervisor firmware?");
  if (confirmed && (versionResult == VERSION_UNKNOWN))
    confirmed = confirm("Current firmware version is unknown. Are you sure?");
  if (!confirmed)
  {
    Serial.println("Update cancelled. Press RESET to start again");
    setRGB(false, false, false);
    return;
  }

  bool success = updateFirmware(alreadyInBootloader);

  if (success)
  {
    Serial.println("SUCCESS: the power supervisor firmware has been updated");
    setRGB(false, true, false); // Green
    delay(2000);

    // Start the new firmware. It begins by turning the main power off and back on, so the ESP32-S3 restarts too
    Serial.println("Sending Go: the supervisor will restart. Its startup turns the power off and back on, so the ESP32-S3 will restart too");
    Serial.flush();
    delay(100);
    if (!bootloaderGo(FLASH_START))
      Serial.println("Go command failed! Press RESET to try again");
  }
  else
  {
    Serial.println("FAILURE: the power supervisor firmware update failed");
    Serial.println("Go has NOT been sent: the supervisor stays in its bootloader. Press RESET to try again");
    Serial.println("Do not remove the power until the update has succeeded");
    setRGB(true, false, false); // Red
    delay(2000);
  }
}

void loop()
{
  delay(1000); // Nothing to do. (After a successful update, the power is turned off and on again)
}
