/* STM32G030 Power Supervisor - for the SparkFun RockBLOCK 9604 Shield

By Claude. Directed by P.C. for SparkFun Electronics, November 2026.

This code configures the STM32G030F6P6 on the SparkFun RockBLOCK 9604 Shield as a power supervisor

Written for and compiled with the Arduino IDE / CLI using the ST Microelectronics STM32 "STM32duino" board package
https://github.com/stm32duino

Set USART Support to Disabled (no Serial support) - we can not access USART1 TX and RX

Connections:
Pin 1   PB7  I2C SDA   : Supervisor I2C bus data. Pin Alternate Function 6 (AF6)
Pin 7   PA0  BUCK_EN   : Drive high to enable the AP63357DV buck regulator - to provide 5.16V power to the power mux & switch
Pin 8   PA1  PWR_EN    : Drive low to enable the LM66200 power mux switch - to provide ~5V to the main (and peripheral) power zones
Pin 9   PA2  I2C_ISO   : Drive high to connect the supervisor I2C bus to the external microcontroller I2C bus. Pull low to isolate
Pin 10  PA3  LOW       : Pulled low by the MCP809T-315 power monitor when the supervisor 3.3V rail is failing
Pin 11  PA4  IMU_INT1  : INT1 from the LSM6DSOX IMU - used for wake-on-motion
Pin 12  PA5  SUP_LED   : Drive high to illuminate the yellow SUP LED
Pin 13  PA6  N/C
Pin 14  PA7  MIC       : Analog signal from the ZTS6117 MEMS MIC - used for wake-on-sound
Pin 15  PB0  N/C
Pin 16  PA11 MIC_PWR   : Drive high to provide power to the MEMS MIC. Drive low to disable the MIC and save 120uA current draw
Pin 17  PA12 N/C
Pin 18  SWDIO          : For device programming via the debug header
Pin 19  SWCLK          : For device programming via the debug header
Pin 20  PB6  I2C SCL   : Supervisor I2C bus clock. Pin Alternate Function 6 (AF6)

This STM32 emulates a single I2C peripheral (address 0x49, unshifted) with multiple 'registers'.
These registers configure the behaviour of the power supervisor.
Written values are stored in a small page of flash memory and are preserved between resets and power cycles.
* Register 0x00 : 16-bit (big-endian) : read-write : sleep duration in seconds : Default value 0x0005 (5 seconds). Minimum value: 0x0005. Maximum value 0xA8C0 (12 hours).
* Register 0x01 : 8-bit : read-write : wake on motion (wake on IMU interrupt) : Default value 0x00 (disabled). Possible values: 0x00 (disabled) and 0x01 (enabled).
* Register 0x02 : 8-bit : read-write : wake on sound (wake on MIC signal) : Default value 0x00 (disabled). Possible values: 0x00 (disabled) and 0x01 (enabled).
* Register 0x03 : 16-bit (big-endian) limited to 12 bits : read-write : MIC ADC High Threshold : Default value 0x0FFF. Minimum value: 0x0000. Maximum value 0x0FFF.
* Register 0x04 : 16-bit (big-endian) limited to 12 bits : read-only : instantaneous MIC ADC reading. Not present in flash memory.
* Register 0x05 : 8-bit : write-only : writing 0x55 to this register places the supervisor into "State: SLEEP". Not present in flash memory. All other values are ignored.
* Register 0x06 : 8-bit : write-only : writing 0x66 to this register places the supervisor into "State: UPDATE". Not present in flash memory. All other values are ignored.
* Register 0x07 : 16-bit (big-endian) : read only : the FIRMWARE_VERSION (MSB is the major version, LSB is the minor version).

Register values in flash memory:
* The register values are stored in a small page of flash memory
* The bytes are arranged as:
    * Address (Base + 0x0000) : Register 0x00 MSB
    * Address (Base + 0x0001) : Register 0x00 LSB
    * Address (Base + 0x0002) : Register 0x01
    * Address (Base + 0x0003) : Register 0x02
    * Address (Base + 0x0004) : Register 0x03 MSB
    * Address (Base + 0x0005) : Register 0x03 LSB
    * Address (Base + 0x0006) : Fletcher-16 checksum MSB : 8-bit sum of sums of all bytes from (Base + 0x0000) to (Base + 0x0005)
    * Address (Base + 0x0007) : Fletcher-16 checksum LSB : 8-bit sum of all bytes from (Base + 0x0000) to (Base + 0x0005)
* The Fletcher-16 checksum allows the flash memory contents to be validated

Wake-on-motion:
* An external microcontroller will configure the LSM6DSOX IMU via I2C to generate an IMU_INT1 interrupt on motion
* Although it would be possible for the STM32G030 to act as a Bus Master and configure the IMU via I2C, that feature is not required at this time

Wake-on-sound:
* An external microcontroller will sample the MIC analog signal over several seconds by reading the instantaneous MIC ADC values from Register 0x04
* The external microcontroller will write the MIC ADC High Threshold to Register 0x03
* Wake-on-sound is enabled by writing 0x01 to Register 0x02. An Analog Watchdog will generate an interrupt when the MIC signal exceeds the High Threshold

Firmware states:
* "State: WAKING"
    * After waking from the low power sleep state or after a processor reset / power on, the code :
        * Sets the processor clock to run at reduced clock speed (2MHz)
        * Configures LOW as an input with pull-up
        * Configures IMU_INT1 as an input with no pull-up (see "IMU_INT1" below)
        * Configures MIC as an analog input
        * Waits for 750ms (greater than MCP809 tRPU 700ms Max)
        * Sets the processor clock to run at full speed (64MHz)
        * Reads the MCP809T-315 power monitor LOW signal
            * If the voltage is low, the code enters "State: SLEEP"
            * If the voltage is OK, the code enters "State: FLASH"
* "State: FLASH"
    * The code validates the contents of the register values in flash memory by confirming the Fletcher-16 checksum
    * If the flash memory checksum is valid, the code enters "State: AWAKE"
    * If the flash memory checksum is invalid:
        * The small page of flash memory containing the register values is erased
        * The register default values plus their Fletcher-16 checksum are written to the small page of flash memory
        * The code enters "State: AWAKE"
* "State: SLEEP"
    * The code validates the contents of the register values in flash memory by confirming the Fletcher-16 checksum
    * If the flash memory checksum is invalid, the code assumes a sleep duration of 5 seconds
    * If the flash memory checksum is valid, the sleep duration is read from Register 0x00
    * If the flash memory checksum is valid and Register 0x01 contains 0x01, the code:
        * Attaches a falling-edge interrupt to the IMU_INT1 pin
        * Makes preparations to allow the IMU_INT1 interrupt to wake the processor from the low power sleep state
    * If the flash memory checksum is valid and Register 0x02 contains 0x01, the code:
        * Prepares an Analog Watchdog on the MIC pin
        * Attaches an interrupt to the Analog Watchdog using the high threshold defined in Register 0x03
        * Makes preparations to allow the Analog Watchdog interrupt to wake the processor from the low power sleep state
    * The code:
        * Drives I2C_ISO low to isolate the I2C bus
        * If Register 0x02 contains 0x00, MIC_PWR is driven low to disable the microphone
        * Drives SUP_LED low to disable the SUP LED
        * Drives PWR_EN high to disable the power mux switch
        * Drives BUCK_EN low to disable the buck regulator
        * Goes into the lowest possible power mode:
            * For the specified duration, defined by Register 0x00
            * Until an IMU_INT1 wake-on-motion interrupt is received (if enabled)
            * Until a MIC Analog Watchdog wake-on-sound interrupt is received (if enabled)
* "State: AWAKE"
    * The code:
        * Drives BUCK_EN high to enable the buck regulator
        * Waits 100ms
        * Drives PWR_EN low to enable the power mux switch
        * Waits 100ms
        * Drives SUP_LED high to enable the SUP LED
        * Drives I2C_ISO high to enable I2C communication with the external microcontroller
        * In a loop:
            * Monitors the LOW signal using an interrupt
                * If the voltage fails (LOW goes low), the code goes immediately into "State: SLEEP" described above
            * Monitors the I2C bus for configuration Register reads and writes
            * Any values written to Registers 0x00 to 0x03 are saved in flash memory. The Fletcher-16 checksum is calculated and written to flash memory
            * When the external microcontroller reads Register 0x04, the STM32G030 returns the instantaneous MIC pin analog reading
            * When the external microcontroller writes 0x55 to Register 0x05, the code enters "State: SLEEP"
            * If the external microcontroller writes 0x66 to Register 0x06, the code enters "State: UPDATE"
* "State: UPDATE"
    * This state allows the external microcontroller to update the firmware on the STM32G030 over I2C using the STM32 bootloader
    * The code vectors to system memory address 0x1FFF0000
    * See ST Application Notes AN2606 and AN4221 for more details
    * During the update, the STM32G030's I2C Address will be 0x56 (unshifted), not 0x49
    * Before the jump, the peripherals used by this code (I2C1, ADC, PWR, SYSCFG) are returned to their reset state,
      so the bootloader starts much as it would after a reset
    * The bootloader releases the GPIO pins: BUCK_EN, PWR_EN, I2C_ISO and SUP_LED are no longer driven. Their levels
      are set by the external resistors only. The main power stays on during the update only if BUCK_EN is pulled
      up and PWR_EN is pulled down. (I2C_ISO is pulled up on the PCA9306 EN pin, so the I2C connection stays enabled)

SparkFun code, firmware, and software is released under the MIT License(http://opensource.org/licenses/MIT).

SPDX-License-Identifier: MIT

  The MIT License (MIT)

  Copyright (c) 2026 SparkFun Electronics
  Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
  associated documentation files (the "Software"), to deal in the Software without restriction,
  including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
  and/or sell copies of the Software, and to permit persons to whom the Software is furnished to
  do so, subject to the following conditions:
  The above copyright notice and this permission notice shall be included in all copies or substantial
  portions of the Software.
  THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
  NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
  IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
  WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE
  SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

*/

/*
Implementation notes:

* Low power modes:
    * If wake-on-sound is disabled, the supervisor uses Stop 1 mode - the lowest power mode which retains SRAM and GPIO
      state and can still be woken by the RTC wakeup timer and EXTI (IMU_INT1). The sleep duration is timed by the RTC
      wakeup timer, clocked by the internal 32kHz LSI oscillator (+/- 5%). The duration resolution is 1 second
    * The STM32G030 ADC (and so the Analog Watchdog) does not operate in Stop mode and the G030 has no comparators.
      So, if wake-on-sound is enabled, the supervisor uses Low-power sleep mode instead: the system clock is reduced to 2MHz
      (HSI16 / 8), the PLL is disabled, the low-power regulator is selected and the ADC converts the MIC signal continuously
      (~38k samples per second) with Analog Watchdog 1 monitoring the High Threshold. This draws more current than Stop 1,
      but is the lowest power mode in which the Analog Watchdog can operate
    * Standby mode is not used: it does not retain the GPIO output states (BUCK_EN, PWR_EN, etc.) and cannot be woken by the ADC
    * All wake sources are polled with interrupts masked (PRIMASK) before and after WFI, so a wake event can not be missed
      and the RTC and ADC interrupt handlers are never actually executed
    * After every wake (and after reset), the code enters "State: WAKING" running at low clock speed (2MHz, Low-power run
      mode). The processor sleeps (WFI) between SysTick interrupts during the 750ms wait, then switches to the full
      speed 64MHz PLL clock (SystemClock_Config) before reading LOW

* Flash memory:
    * The register values are stored in the last 2kB page of the 32kB flash (0x08007800). The firmware must be smaller than
      30kB. This is checked at run time: if the firmware overlaps the page, the registers are held in RAM only
    * The 8 bytes (6 register bytes + checksum) are programmed as a single 64-bit double-word, as the STM32G0 requires
    * The Fletcher-16 checksum uses the standard modulo-255 sums. Erased flash (all 0xFF) always fails the checksum
    * The stored values are also range-checked. Out-of-range values are treated as an invalid checksum
    * Flash is only erased and re-written if the register values have actually changed - to minimise flash wear
      (the STM32G0 flash is rated for 10,000 erase cycles)
    * Flash is never written while LOW is asserted (supervisor 3.3V rail failing)
    * If an ECC double-error is detected while reading the page (e.g. power was lost during programming), the NMI handler
      clears the error and the contents are treated as invalid

* I2C register access:
    * To write: START, address 0x49 + W, register, data bytes (MSB first for 16-bit registers), STOP
    * To read: START, address 0x49 + W, register, (repeated) START, address 0x49 + R, read 1 or 2 bytes (MSB first), STOP
    * Registers 0x00 and 0x03 require both bytes. Values outside the allowed range are clamped to the min / max
    * Registers 0x01 and 0x02 ignore values other than 0x00 and 0x01
    * Reading a write-only or unknown register returns 0x00
    * Every read reply is padded with 0x00 to 4 bytes. The I2C slave uses clock stretching, so reading more bytes than
      the supervisor provides would hold SCL low and hang the bus. The padding means an over-read returns 0x00 instead
    * Pending register writes are saved to flash before entering "State: SLEEP" or "State: UPDATE" on request
    * Register 0x04 returns the most recent MIC reading. The MIC is sampled continuously in the "State: AWAKE" loop

* Additional behaviour not explicitly defined in the requirements above:
    * MIC_PWR is driven high in "State: AWAKE" so that Register 0x04 returns valid readings
    * If MIC_PWR was low when entering "State: SLEEP" with wake-on-sound enabled, the code waits MIC_SETTLE_MS for the
      MIC output to settle before arming the Analog Watchdog
    * The Analog Watchdog wakes the supervisor when the MIC reading is *above* the High Threshold. With the default
      threshold (0x0FFF) the watchdog can never fire. The external microcontroller must write a lower threshold
    * IMU_INT1 wake is on the falling edge. If IMU_INT1 is already low (latched) when entering sleep, no edge will occur and
      the supervisor will wake only on the timer (or sound)
    * IMU_INT1 is an input with no pull-up. The LSM6DSOX samples its INT1 pin during power-on: INT1 must be low (or
      unconnected) then if I2C is used. If INT1 is high at power-on, only I3C is active and the IMU does not answer on I2C.
      The IMU and the supervisor power up together, so a supervisor pull-up could hold INT1 high while the IMU boots.
      INT1 has an internal pull-down in the IMU until it is configured. For wake-on-motion, the external microcontroller
      must configure INT1 as active-low (H_LACTIVE = 1) and push-pull (PP_OD = 0), so the IMU drives INT1 high when inactive
    * The LOW interrupt service routine isolates the I2C bus and disables the power mux switch and buck regulator immediately,
      before the main loop enters "State: SLEEP"
*/

// Firmware version
const uint16_t FIRMWARE_VERSION = 0x0101; // Version 1.1

#include <Wire.h>

// I2C address
const uint8_t I2C_ADDR = 0x49;

// Pins
const uint32_t BUCK_EN_PIN = PA0;
const uint32_t PWR_EN_PIN = PA1;
const uint32_t I2C_ISO_PIN = PA2;
const uint32_t LOW_PIN = PA3; // MCP809T-315 output. Can not be called "LOW" - that is an Arduino macro
const uint32_t IMU_INT1_PIN = PA4;
const uint32_t SUP_LED_PIN = PA5;
const uint32_t MIC_PIN = PA7;
const uint32_t MIC_ADC_CHANNEL = 7; // PA7 is ADC1_IN7
const uint32_t MIC_PWR_PIN = PA11;
const uint32_t SDA_PIN = PB7;
const uint32_t SCL_PIN = PB6;

// Registers
const uint8_t REG_SLEEP_DURATION = 0x00;
const uint8_t REG_WAKE_ON_MOTION = 0x01;
const uint8_t REG_WAKE_ON_SOUND = 0x02;
const uint8_t REG_MIC_THRESHOLD = 0x03;
const uint8_t REG_MIC_READING = 0x04;
const uint8_t REG_SLEEP = 0x05;
const uint8_t REG_UPDATE = 0x06;
const uint8_t REG_FIRMWARE_VERSION = 0x07;

const uint8_t SLEEP_MAGIC = 0x55;
const uint8_t UPDATE_MAGIC = 0x66;

// Register defaults and limits
const uint16_t SLEEP_DURATION_DEFAULT = 0x0005;
const uint16_t SLEEP_DURATION_MIN = 0x0005;
const uint16_t SLEEP_DURATION_MAX = 0xA8C0; // 12 hours
const uint8_t WAKE_ON_MOTION_DEFAULT = 0x00;
const uint8_t WAKE_ON_SOUND_DEFAULT = 0x00;
const uint16_t MIC_THRESHOLD_DEFAULT = 0x0FFF;
const uint16_t MIC_THRESHOLD_MAX = 0x0FFF;

// Timing
const uint32_t POWER_UP_DELAY_MS = 100; // Delay after BUCK_EN and after PWR_EN
const uint32_t MIC_SETTLE_MS = 100;     // Delay after powering the MIC before arming the Analog Watchdog
const uint32_t LOW_SETTLE_MS = 750;     // Delay in State: WAKING before reading LOW. Greater than MCP809 tRPU (700ms max)

// Flash storage - the last 2kB page of the 32kB flash
const uint32_t CONFIG_FLASH_SIZE = 32 * 1024;
const uint32_t CONFIG_PAGE_ADDR = FLASH_BASE + CONFIG_FLASH_SIZE - FLASH_PAGE_SIZE; // 0x08007800
const uint32_t CONFIG_PAGE_NUM = (CONFIG_PAGE_ADDR - FLASH_BASE) / FLASH_PAGE_SIZE; // Page 15
const uint8_t CONFIG_BYTES = 8;

// System memory (bootloader)
const uint32_t BOOTLOADER_ADDR = 0x1FFF0000;

// Linker symbols - used to check that the firmware does not overlap the config page
extern "C" {
  extern uint32_t _sidata;
  extern uint32_t _sdata;
  extern uint32_t _edata;
  void SystemClock_Config(void);
}

// Firmware states
typedef enum {
  STATE_WAKING = 0,
  STATE_FLASH,
  STATE_SLEEP,
  STATE_AWAKE,
  STATE_UPDATE
} supervisorState_e;

static supervisorState_e state = STATE_WAKING;

// Register values held in RAM. Written by the I2C receive ISR. Saved to flash by the main loop
static volatile uint16_t regSleepDuration = SLEEP_DURATION_DEFAULT;
static volatile uint8_t regWakeOnMotion = WAKE_ON_MOTION_DEFAULT;
static volatile uint8_t regWakeOnSound = WAKE_ON_SOUND_DEFAULT;
static volatile uint16_t regMicThreshold = MIC_THRESHOLD_DEFAULT;
static volatile uint16_t micReading = 0;

static volatile uint8_t registerPointer = 0;
static volatile bool registersDirty = false;
static volatile bool sleepRequested = false;
static volatile bool updateRequested = false;
static volatile bool lowVoltageDetected = false;
static volatile bool imuInterruptSeen = false;
static volatile bool flashEccError = false;
static volatile bool rtcWakeSeen = false;
static volatile bool micWakeSeen = false;

static bool wireActive = false;
static bool micPowered = false;

// ------------------------------------------------------------------------------------------------
// Interrupt handlers

// Flash ECC double-errors generate an NMI on the STM32G0. Clear the error and flag it, so a
// corrupted config page is treated as invalid instead of locking up the processor
extern "C" void NMI_Handler(void)
{
  if (FLASH->ECCR & FLASH_ECCR_ECCD)
  {
    FLASH->ECCR |= FLASH_ECCR_ECCD; // Write 1 to clear
    flashEccError = true;
    return;
  }
  while (1)
    ; // Any other NMI source is fatal
}

// The RTC and ADC wake interrupts are normally left pending (interrupts are masked while sleeping)
// and cleared without these handlers running. They are defined as a safety net only: they clear
// and disable the source, and record the wake, instead of falling into the default infinite loop
extern "C" void RTC_TAMP_IRQHandler(void)
{
  if (RTC->SR & RTC_SR_WUTF)
    rtcWakeSeen = true;
  RTC->SCR = RTC_SCR_CWUTF | RTC_SCR_CALRAF | RTC_SCR_CTSF | RTC_SCR_CTSOVF;
  NVIC_DisableIRQ(RTC_TAMP_IRQn);
}

extern "C" void ADC1_IRQHandler(void)
{
  if (ADC1->ISR & ADC_ISR_AWD1)
    micWakeSeen = true;
  ADC1->IER = 0;
  ADC1->ISR = 0xFFFFFFFF;
  NVIC_DisableIRQ(ADC1_IRQn);
}

// LOW (MCP809T-315) falling edge: the supervisor 3.3V rail is failing. Shut down immediately
void lowVoltageISR()
{
  lowVoltageDetected = true;
  digitalWrite(I2C_ISO_PIN, LOW);
  digitalWrite(PWR_EN_PIN, HIGH);
  digitalWrite(BUCK_EN_PIN, LOW);
}

// IMU_INT1 falling edge. The wake itself is detected via the EXTI pending flag
void imuISR()
{
  imuInterruptSeen = true;
}

// ------------------------------------------------------------------------------------------------
// I2C

// Executes whenever data is received from the controller. The first byte is the register address
void receiveEvent(int howMany)
{
  (void)howMany;
  uint8_t buf[4];
  uint8_t count = 0;

  while (Wire.available())
  {
    uint8_t c = Wire.read();
    if (count < sizeof(buf))
      buf[count++] = c;
  }

  if (count == 0)
    return;

  registerPointer = buf[0];

  if (count == 1)
    return; // Register address only - a read will follow

  switch (buf[0])
  {
  case REG_SLEEP_DURATION:
    if (count >= 3)
    {
      uint16_t val = ((uint16_t)buf[1] << 8) | buf[2];
      if (val < SLEEP_DURATION_MIN)
        val = SLEEP_DURATION_MIN;
      if (val > SLEEP_DURATION_MAX)
        val = SLEEP_DURATION_MAX;
      regSleepDuration = val;
      registersDirty = true;
    }
    break;
  case REG_WAKE_ON_MOTION:
    if (buf[1] <= 0x01)
    {
      regWakeOnMotion = buf[1];
      registersDirty = true;
    }
    break;
  case REG_WAKE_ON_SOUND:
    if (buf[1] <= 0x01)
    {
      regWakeOnSound = buf[1];
      registersDirty = true;
    }
    break;
  case REG_MIC_THRESHOLD:
    if (count >= 3)
    {
      uint16_t val = ((uint16_t)buf[1] << 8) | buf[2];
      if (val > MIC_THRESHOLD_MAX)
        val = MIC_THRESHOLD_MAX;
      regMicThreshold = val;
      registersDirty = true;
    }
    break;
  case REG_SLEEP:
    if (buf[1] == SLEEP_MAGIC)
      sleepRequested = true;
    break;
  case REG_UPDATE:
    if (buf[1] == UPDATE_MAGIC)
      updateRequested = true;
    break;
  default: // REG_MIC_READING and REG_FIRMWARE_VERSION are read-only. Unknown registers are ignored
    break;
  }
}

// Executes whenever data is requested by the controller. Returns the register selected by registerPointer.
// The reply is always padded with 0x00 to REQUEST_REPLY_LEN bytes. The I2C slave uses clock stretching: if the
// controller reads more bytes than were written here, the I2C peripheral holds SCL low while it waits for more
// data - which never comes - and the whole bus is stuck. Padding the reply means a controller can read an 8-bit
// register as 16 bits, or read an unknown register, without hanging the bus. If the controller reads fewer bytes,
// it NACKs the last byte it wants and the remaining bytes are discarded
const uint8_t REQUEST_REPLY_LEN = 4;
void requestEvent()
{
  uint8_t buf[REQUEST_REPLY_LEN] = {0, 0, 0, 0};
  uint16_t val;

  switch (registerPointer)
  {
  case REG_SLEEP_DURATION:
    val = regSleepDuration;
    buf[0] = val >> 8;
    buf[1] = val & 0xFF;
    break;
  case REG_WAKE_ON_MOTION:
    buf[0] = regWakeOnMotion;
    break;
  case REG_WAKE_ON_SOUND:
    buf[0] = regWakeOnSound;
    break;
  case REG_MIC_THRESHOLD:
    val = regMicThreshold;
    buf[0] = val >> 8;
    buf[1] = val & 0xFF;
    break;
  case REG_MIC_READING:
    val = micReading;
    buf[0] = val >> 8;
    buf[1] = val & 0xFF;
    break;
  case REG_FIRMWARE_VERSION:
    buf[0] = FIRMWARE_VERSION >> 8;   // Major
    buf[1] = FIRMWARE_VERSION & 0xFF; // Minor
    break;
  default: // Write-only and unknown registers return 0x00
    break;
  }

  Wire.write(buf, REQUEST_REPLY_LEN); // Always padded - see above
}

static void startI2C()
{
  if (wireActive)
    return;
  registerPointer = 0;
  Wire.setSDA(SDA_PIN);
  Wire.setSCL(SCL_PIN);
  Wire.begin(I2C_ADDR, false, false); // No general call. Clock stretching enabled
  Wire.onRequest(requestEvent);
  Wire.onReceive(receiveEvent);
  wireActive = true;
}

static void stopI2C()
{
  if (!wireActive)
    return;
  Wire.end();
  wireActive = false;
}

// ------------------------------------------------------------------------------------------------
// Flash

// Fletcher-16: MSB = sum of sums, LSB = sum. Both modulo 255
static uint16_t fletcher16(const uint8_t *data, uint8_t len)
{
  uint16_t sum1 = 0;
  uint16_t sum2 = 0;
  for (uint8_t i = 0; i < len; i++)
  {
    sum1 = (sum1 + data[i]) % 255;
    sum2 = (sum2 + sum1) % 255;
  }
  return (sum2 << 8) | sum1;
}

static void packConfig(uint8_t *bytes, uint16_t sleepDuration, uint8_t wakeOnMotion, uint8_t wakeOnSound, uint16_t micThreshold)
{
  bytes[0] = sleepDuration >> 8;
  bytes[1] = sleepDuration & 0xFF;
  bytes[2] = wakeOnMotion;
  bytes[3] = wakeOnSound;
  bytes[4] = micThreshold >> 8;
  bytes[5] = micThreshold & 0xFF;
  uint16_t checksum = fletcher16(bytes, 6);
  bytes[6] = checksum >> 8;
  bytes[7] = checksum & 0xFF;
}

// Check the firmware image does not extend into the config page
static bool configPageIsFree()
{
  uint32_t imageEnd = (uint32_t)&_sidata + ((uint32_t)&_edata - (uint32_t)&_sdata);
  return (imageEnd <= CONFIG_PAGE_ADDR);
}

// Read and validate the register values in flash. Returns true if the checksum and values are valid
static bool readConfigFromFlash(uint16_t *sleepDuration, uint8_t *wakeOnMotion, uint8_t *wakeOnSound, uint16_t *micThreshold)
{
  if (!configPageIsFree())
    return false;

  uint8_t bytes[CONFIG_BYTES];
  flashEccError = false;
  memcpy(bytes, (const void *)CONFIG_PAGE_ADDR, CONFIG_BYTES);
  if (flashEccError)
    return false;

  uint16_t checksum = fletcher16(bytes, 6);
  if ((bytes[6] != (checksum >> 8)) || (bytes[7] != (checksum & 0xFF)))
    return false;

  uint16_t sleepVal = ((uint16_t)bytes[0] << 8) | bytes[1];
  uint16_t threshVal = ((uint16_t)bytes[4] << 8) | bytes[5];
  if ((sleepVal < SLEEP_DURATION_MIN) || (sleepVal > SLEEP_DURATION_MAX) || (bytes[2] > 0x01) || (bytes[3] > 0x01) || (threshVal > MIC_THRESHOLD_MAX))
    return false;

  *sleepDuration = sleepVal;
  *wakeOnMotion = bytes[2];
  *wakeOnSound = bytes[3];
  *micThreshold = threshVal;
  return true;
}

// Erase the config page and write the register values plus checksum. Skipped if flash already holds these values
static bool writeConfigToFlash(uint16_t sleepDuration, uint8_t wakeOnMotion, uint8_t wakeOnSound, uint16_t micThreshold)
{
  if (!configPageIsFree())
    return false;

  uint8_t bytes[CONFIG_BYTES];
  packConfig(bytes, sleepDuration, wakeOnMotion, wakeOnSound, micThreshold);

  flashEccError = false;
  if ((memcmp(bytes, (const void *)CONFIG_PAGE_ADDR, CONFIG_BYTES) == 0) && !flashEccError)
    return true; // Already stored - avoid unnecessary flash wear

  uint64_t doubleWord;
  memcpy(&doubleWord, bytes, CONFIG_BYTES); // Little-endian: bytes[0] is at CONFIG_PAGE_ADDR

  bool ok = false;
  HAL_FLASH_Unlock();
  FLASH->SR = FLASH_SR_ERRORS; // Clear any previous errors (write 1 to clear)

  FLASH_EraseInitTypeDef erase = {};
  erase.TypeErase = FLASH_TYPEERASE_PAGES;
  erase.Page = CONFIG_PAGE_NUM;
  erase.NbPages = 1;
  uint32_t pageError = 0;

  if (HAL_FLASHEx_Erase(&erase, &pageError) == HAL_OK)
  {
    if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, CONFIG_PAGE_ADDR, doubleWord) == HAL_OK)
      ok = true;
  }
  HAL_FLASH_Lock();

  flashEccError = false;
  if (ok)
    ok = (memcmp(bytes, (const void *)CONFIG_PAGE_ADDR, CONFIG_BYTES) == 0) && !flashEccError;
  return ok;
}

// Save the RAM register values to flash, if they have been changed over I2C
static void saveRegistersIfDirty()
{
  if (!registersDirty)
    return;

  noInterrupts();
  uint16_t sleepDuration = regSleepDuration;
  uint8_t wakeOnMotion = regWakeOnMotion;
  uint8_t wakeOnSound = regWakeOnSound;
  uint16_t micThreshold = regMicThreshold;
  registersDirty = false;
  interrupts();

  writeConfigToFlash(sleepDuration, wakeOnMotion, wakeOnSound, micThreshold);
}

// ------------------------------------------------------------------------------------------------
// RTC wakeup timer (LSI clock, 1Hz ck_spre)

static void rtcInit()
{
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_RCC_RTCAPB_CLK_ENABLE();
  PWR->CR1 |= PWR_CR1_DBP; // Enable backup domain write access

  RCC->CSR |= RCC_CSR_LSION;
  while (!(RCC->CSR & RCC_CSR_LSIRDY))
    ;

  // Select LSI as the RTC clock. Changing RTCSEL requires a backup domain reset
  if ((RCC->BDCR & RCC_BDCR_RTCSEL) != RCC_BDCR_RTCSEL_1)
  {
    RCC->BDCR |= RCC_BDCR_BDRST;
    RCC->BDCR &= ~RCC_BDCR_BDRST;
    RCC->BDCR = (RCC->BDCR & ~RCC_BDCR_RTCSEL) | RCC_BDCR_RTCSEL_1;
  }
  RCC->BDCR |= RCC_BDCR_RTCEN;

  // Prescalers: 32kHz / (127 + 1) / (249 + 1) = 1Hz
  RTC->WPR = 0xCA;
  RTC->WPR = 0x53;
  RTC->ICSR |= RTC_ICSR_INIT;
  while (!(RTC->ICSR & RTC_ICSR_INITF))
    ;
  RTC->PRER = 249;               // PREDIV_S (first write)
  RTC->PRER |= (127UL << 16);    // PREDIV_A (second write)
  RTC->ICSR &= ~RTC_ICSR_INIT;
  RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
  RTC->WPR = 0xFF;
}

static void rtcStartWakeup(uint16_t seconds)
{
  RTC->WPR = 0xCA;
  RTC->WPR = 0x53;
  RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
  while (!(RTC->ICSR & RTC_ICSR_WUTWF))
    ;
  RTC->WUTR = seconds - 1;                                                   // Period = (WUTR + 1) seconds
  RTC->CR = (RTC->CR & ~RTC_CR_WUCKSEL) | (0x4UL << RTC_CR_WUCKSEL_Pos);     // ck_spre (1Hz)
  RTC->SCR = RTC_SCR_CWUTF;
  RTC->CR |= RTC_CR_WUTE | RTC_CR_WUTIE;
  RTC->WPR = 0xFF;

  EXTI->IMR1 |= EXTI_IMR1_IM19; // RTC wakeup is EXTI line 19 (direct)
  NVIC_ClearPendingIRQ(RTC_TAMP_IRQn);
  NVIC_EnableIRQ(RTC_TAMP_IRQn); // Interrupts are masked by PRIMASK. The handler never runs
}

static void rtcStopWakeup()
{
  RTC->WPR = 0xCA;
  RTC->WPR = 0x53;
  RTC->CR &= ~(RTC_CR_WUTE | RTC_CR_WUTIE);
  RTC->SCR = RTC_SCR_CWUTF;
  RTC->WPR = 0xFF;

  EXTI->IMR1 &= ~EXTI_IMR1_IM19;
  NVIC_DisableIRQ(RTC_TAMP_IRQn);
  NVIC_ClearPendingIRQ(RTC_TAMP_IRQn);
}

// ------------------------------------------------------------------------------------------------
// Wake-on-sound: ADC continuous conversion with Analog Watchdog 1

static void shortDelay(uint32_t loops)
{
  for (volatile uint32_t i = 0; i < loops; i++)
    ;
}

static void adcStartWatchdog(uint16_t threshold)
{
  __HAL_RCC_ADC_CLK_ENABLE();

  ADC1->CR = 0;                                         // Ensure ADC is disabled
  ADC1->CFGR2 = ADC_CFGR2_CKMODE_1 | ADC_CFGR2_CKMODE_0; // Synchronous clock: PCLK / 1 (2MHz in low-power sleep)
  ADC1->CR = ADC_CR_ADVREGEN;                           // Enable the ADC voltage regulator
  shortDelay(100);                                      // tADCVREG_STUP = 20us

  ADC1->CR |= ADC_CR_ADCAL; // Calibrate
  while (ADC1->CR & ADC_CR_ADCAL)
    ;
  shortDelay(10);

  ADC1->CFGR1 = (MIC_ADC_CHANNEL << ADC_CFGR1_AWD1CH_Pos) // Watchdog on the MIC channel
                | ADC_CFGR1_AWD1EN | ADC_CFGR1_AWD1SGL
                | ADC_CFGR1_CONT     // Continuous conversion
                | ADC_CFGR1_OVRMOD;  // Overwrite data on overrun. 12-bit, right aligned, software trigger
  ADC1->SMPR = ADC_SMPR_SMP1_2 | ADC_SMPR_SMP1_0; // 39.5 cycles. 39.5 + 12.5 = 52 cycles = ~38ksps at 2MHz
  ADC1->AWD1TR = ((uint32_t)threshold << ADC_AWD1TR_HT1_Pos) | (0UL << ADC_AWD1TR_LT1_Pos);
  ADC1->CHSELR = (1UL << MIC_ADC_CHANNEL);
  while (!(ADC1->ISR & ADC_ISR_CCRDY))
    ;
  ADC1->ISR = ADC_ISR_CCRDY;

  ADC1->ISR = ADC_ISR_ADRDY;
  ADC1->CR |= ADC_CR_ADEN;
  while (!(ADC1->ISR & ADC_ISR_ADRDY))
    ;

  ADC1->ISR = 0xFFFFFFFF; // Clear all flags
  ADC1->IER = ADC_IER_AWD1IE;
  NVIC_ClearPendingIRQ(ADC1_IRQn);
  NVIC_EnableIRQ(ADC1_IRQn); // Interrupts are masked by PRIMASK. The handler never runs

  ADC1->CR |= ADC_CR_ADSTART;
}

static void adcStopWatchdog()
{
  if (ADC1->CR & ADC_CR_ADSTART)
  {
    ADC1->CR |= ADC_CR_ADSTP;
    while (ADC1->CR & ADC_CR_ADSTP)
      ;
  }
  if (ADC1->CR & ADC_CR_ADEN)
  {
    ADC1->CR |= ADC_CR_ADDIS;
    while (ADC1->CR & ADC_CR_ADEN)
      ;
  }
  ADC1->IER = 0;
  ADC1->ISR = 0xFFFFFFFF;
  ADC1->CR = 0; // Disable the voltage regulator

  NVIC_DisableIRQ(ADC1_IRQn);
  NVIC_ClearPendingIRQ(ADC1_IRQn);

  // Return the ADC to its reset state, ready for analogRead
  __HAL_RCC_ADC_FORCE_RESET();
  __HAL_RCC_ADC_RELEASE_RESET();
  __HAL_RCC_ADC_CLK_DISABLE();
}

// ------------------------------------------------------------------------------------------------
// Clocks

// Switch SYSCLK to HSI16 / 8 (2MHz) and stop the PLL. Used for low-power sleep (wake-on-sound)
// and for the LOW_SETTLE_MS wait in "State: WAKING". The SysTick is re-configured for 2MHz, so
// millis() and delay() remain correct
static void enterLowSpeedClock()
{
  RCC_ClkInitTypeDef clk = {};
  clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK | RCC_CLOCKTYPE_PCLK1;
  clk.SYSCLKSource = RCC_SYSCLKSOURCE_HSI;
  clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
  clk.APB1CLKDivider = RCC_HCLK_DIV1;
  HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_0);

  RCC_OscInitTypeDef osc = {};
  osc.OscillatorType = RCC_OSCILLATORTYPE_NONE;
  osc.PLL.PLLState = RCC_PLL_OFF;
  HAL_RCC_OscConfig(&osc);

  __HAL_RCC_HSI_CONFIG(RCC_HSI_DIV8);
  SystemCoreClockUpdate();
  HAL_InitTick(uwTickPrio);
}

// Return to the full speed 64MHz PLL clock (and the main regulator)
static void enterFullSpeedClock()
{
  HAL_PWREx_DisableLowPowerRunMode(); // Main regulator, before the clock frequency is increased
  SystemClock_Config();
}

// ------------------------------------------------------------------------------------------------
// States

static supervisorState_e doWaking()
{
  pinMode(LOW_PIN, INPUT_PULLUP);
  pinMode(IMU_INT1_PIN, INPUT); // No pull-up: INT1 must not be high while the LSM6DSOX powers on (see above)
  pinMode(MIC_PIN, INPUT_ANALOG);

  // Wait for the MCP809 reset timeout (tRPU) - and let the LOW pull-up settle.
  // The processor is in Low-power run mode (2MHz) during the wait, and sleeps (WFI) between SysTick interrupts
  uint32_t start = millis();
  while ((millis() - start) < LOW_SETTLE_MS)
    __WFI();

  enterFullSpeedClock();

  if (digitalRead(LOW_PIN) == LOW)
    return STATE_SLEEP;
  return STATE_FLASH;
}

static supervisorState_e doFlash()
{
  uint16_t sleepDuration;
  uint8_t wakeOnMotion;
  uint8_t wakeOnSound;
  uint16_t micThreshold;

  if (!readConfigFromFlash(&sleepDuration, &wakeOnMotion, &wakeOnSound, &micThreshold))
  {
    sleepDuration = SLEEP_DURATION_DEFAULT;
    wakeOnMotion = WAKE_ON_MOTION_DEFAULT;
    wakeOnSound = WAKE_ON_SOUND_DEFAULT;
    micThreshold = MIC_THRESHOLD_DEFAULT;
    writeConfigToFlash(sleepDuration, wakeOnMotion, wakeOnSound, micThreshold);
  }

  noInterrupts();
  regSleepDuration = sleepDuration;
  regWakeOnMotion = wakeOnMotion;
  regWakeOnSound = wakeOnSound;
  regMicThreshold = micThreshold;
  registersDirty = false;
  interrupts();

  return STATE_AWAKE;
}

// Wait for ms milliseconds. Returns false if the supervisor 3.3V rail fails during the wait
static bool waitCheckingLow(uint32_t ms)
{
  uint32_t start = millis();
  while ((millis() - start) < ms)
  {
    if (lowVoltageDetected || (digitalRead(LOW_PIN) == LOW))
      return false;
  }
  return true;
}

static supervisorState_e doAwake()
{
  lowVoltageDetected = false;
  sleepRequested = false;
  updateRequested = false;

  // Monitor LOW from the start, so a brown-out caused by the power-up inrush is caught
  attachInterrupt(digitalPinToInterrupt(LOW_PIN), lowVoltageISR, FALLING);

  if (lowVoltageDetected || (digitalRead(LOW_PIN) == LOW))
    return STATE_SLEEP;

  digitalWrite(BUCK_EN_PIN, HIGH);
  if (!waitCheckingLow(POWER_UP_DELAY_MS))
    return STATE_SLEEP;

  digitalWrite(PWR_EN_PIN, LOW);
  if (!waitCheckingLow(POWER_UP_DELAY_MS))
    return STATE_SLEEP;

  digitalWrite(SUP_LED_PIN, HIGH);
  digitalWrite(MIC_PWR_PIN, HIGH);
  micPowered = true;

  startI2C();
  digitalWrite(I2C_ISO_PIN, HIGH);

  while (1)
  {
    micReading = analogRead(MIC_PIN);

    if (lowVoltageDetected || (digitalRead(LOW_PIN) == LOW))
      return STATE_SLEEP; // Do not write flash while the 3.3V rail is failing

    saveRegistersIfDirty();

    if (updateRequested)
    {
      saveRegistersIfDirty();
      return STATE_UPDATE;
    }

    if (sleepRequested)
    {
      saveRegistersIfDirty();
      return STATE_SLEEP;
    }
  }
}

// Returns true if any armed wake source is pending
static bool wakeSourcePending(bool motion, bool sound)
{
  if (rtcWakeSeen || (RTC->SR & RTC_SR_WUTF))
    return true;
  if (motion && (imuInterruptSeen || (EXTI->FPR1 & EXTI_FPR1_FPIF4)))
    return true;
  if (sound && (micWakeSeen || (ADC1->ISR & ADC_ISR_AWD1)))
    return true;
  return false;
}

static supervisorState_e doSleep()
{
  detachInterrupt(digitalPinToInterrupt(LOW_PIN));
  rtcWakeSeen = false;
  micWakeSeen = false;

  // Validate the flash contents and read the sleep configuration
  uint16_t sleepDuration;
  uint8_t wakeOnMotion;
  uint8_t wakeOnSound;
  uint16_t micThreshold;
  bool valid = readConfigFromFlash(&sleepDuration, &wakeOnMotion, &wakeOnSound, &micThreshold);
  if (!valid)
  {
    sleepDuration = SLEEP_DURATION_DEFAULT;
    wakeOnMotion = 0;
    wakeOnSound = 0;
  }
  bool motion = (wakeOnMotion == 0x01);
  bool sound = (wakeOnSound == 0x01);

  // Shut down
  digitalWrite(I2C_ISO_PIN, LOW);
  stopI2C();
  if (!sound)
  {
    digitalWrite(MIC_PWR_PIN, LOW);
    micPowered = false;
  }
  digitalWrite(SUP_LED_PIN, LOW);
  digitalWrite(PWR_EN_PIN, HIGH);
  digitalWrite(BUCK_EN_PIN, LOW);

  // Prepare wake-on-motion
  if (motion)
  {
    imuInterruptSeen = false;
    attachInterrupt(digitalPinToInterrupt(IMU_INT1_PIN), imuISR, FALLING);
    EXTI->FPR1 = EXTI_FPR1_FPIF4; // Ignore any edge before now
  }

  // Prepare wake-on-sound
  if (sound)
  {
    if (!micPowered)
    {
      digitalWrite(MIC_PWR_PIN, HIGH);
      micPowered = true;
      delay(MIC_SETTLE_MS);
    }
    pinMode(MIC_PIN, INPUT_ANALOG);
    enterLowSpeedClock(); // Must be done before the ADC is configured (synchronous ADC clock)
    adcStartWatchdog(micThreshold);
  }

  // Stop the SysTick so it can not wake the processor
  HAL_SuspendTick();
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;

  __disable_irq();

  rtcStartWakeup(sleepDuration);

  if (sound)
  {
    HAL_PWREx_EnableLowPowerRunMode(); // Low-power regulator. WFI will enter Low-power sleep mode
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
  }
  else
  {
    PWR->CR1 = (PWR->CR1 & ~PWR_CR1_LPMS) | PWR_CR1_LPMS_0; // Stop 1
    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
  }

  // Sleep until a wake source is pending. Interrupts are masked, so WFI returns when any
  // enabled interrupt becomes pending, without executing its handler
  while (!wakeSourcePending(motion, sound))
  {
    __DSB();
    __WFI();
    __ISB();

    if (wakeSourcePending(motion, sound))
      break;

    // Unexpected wake: let any other pending interrupt be serviced, then sleep again
    __enable_irq();
    __disable_irq();
  }

  SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;

  // Disarm all wake sources and clear their pending flags
  rtcStopWakeup();
  if (sound)
    adcStopWatchdog();
  if (motion)
  {
    detachInterrupt(digitalPinToInterrupt(IMU_INT1_PIN));
    EXTI->FPR1 = EXTI_FPR1_FPIF4;
    NVIC_ClearPendingIRQ(EXTI4_15_IRQn);
  }

  __enable_irq();

  // Restore the SysTick. Stay at low clock speed (2MHz) in Low-power run mode for the LOW_SETTLE_MS wait
  // in "State: WAKING". (After Stop 1, the clock is HSI16. If wake-on-sound was enabled, it is already 2MHz)
  HAL_ResumeTick();
  if (!sound)
    enterLowSpeedClock();
  HAL_PWREx_EnableLowPowerRunMode();

  return STATE_WAKING;
}

// Vector to the STM32 system memory bootloader. The power and I2C_ISO outputs are left enabled,
// so the external microcontroller can update the firmware over I2C (bootloader address 0x56)
static void jumpToBootloader()
{
  detachInterrupt(digitalPinToInterrupt(LOW_PIN));
  stopI2C();

  // Return the peripherals used by this code to their reset state, so the bootloader starts with clean peripherals.
  // Wire.end() disables I2C1, but leaves its other registers (own address, timing) configured.
  // The GPIO ports are not reset: the bootloader releases the pins anyway (see "State: UPDATE" above)
  RCC->APBRSTR1 |= RCC_APBRSTR1_I2C1RST | RCC_APBRSTR1_PWRRST;
  RCC->APBRSTR1 &= ~(RCC_APBRSTR1_I2C1RST | RCC_APBRSTR1_PWRRST);
  RCC->APBRSTR2 |= RCC_APBRSTR2_ADCRST | RCC_APBRSTR2_SYSCFGRST;
  RCC->APBRSTR2 &= ~(RCC_APBRSTR2_ADCRST | RCC_APBRSTR2_SYSCFGRST);

  HAL_RCC_DeInit(); // HSI16, PLL off

  __disable_irq();
  SysTick->CTRL = 0;
  SysTick->LOAD = 0;
  SysTick->VAL = 0;
  NVIC->ICER[0] = 0xFFFFFFFF;
  NVIC->ICPR[0] = 0xFFFFFFFF;

  __HAL_RCC_SYSCFG_CLK_ENABLE();
  __HAL_SYSCFG_REMAPMEMORY_SYSTEMFLASH();
  SCB->VTOR = BOOTLOADER_ADDR;

  uint32_t bootStack = *(volatile uint32_t *)BOOTLOADER_ADDR;
  void (*bootloader)(void) = (void (*)(void))(*(volatile uint32_t *)(BOOTLOADER_ADDR + 4));

  __set_MSP(bootStack);
  __enable_irq();
  bootloader();

  while (1)
    ; // Should never get here
}

// ------------------------------------------------------------------------------------------------

void setup()
{
  // Put the outputs into a safe (powered down) state. Set PWR_EN high before it becomes an output
  __HAL_RCC_GPIOA_CLK_ENABLE();
  GPIOA->BSRR = GPIO_PIN_1; // PA1 PWR_EN high
  pinMode(PWR_EN_PIN, OUTPUT);
  digitalWrite(PWR_EN_PIN, HIGH);
  pinMode(BUCK_EN_PIN, OUTPUT);
  digitalWrite(BUCK_EN_PIN, LOW);
  pinMode(I2C_ISO_PIN, OUTPUT);
  digitalWrite(I2C_ISO_PIN, LOW);
  pinMode(SUP_LED_PIN, OUTPUT);
  digitalWrite(SUP_LED_PIN, LOW);
  pinMode(MIC_PWR_PIN, OUTPUT);
  digitalWrite(MIC_PWR_PIN, LOW);
  micPowered = false;

  analogReadResolution(12);

  // Power down the flash in Stop and Low-power sleep modes to save current
  __HAL_RCC_PWR_CLK_ENABLE();
  PWR->CR1 |= PWR_CR1_FPD_STOP | PWR_CR1_FPD_LPSLP;

  rtcInit();

  // Run at low clock speed for the LOW_SETTLE_MS wait in "State: WAKING"
  enterLowSpeedClock();
  HAL_PWREx_EnableLowPowerRunMode();

  state = STATE_WAKING;
}

void loop()
{
  switch (state)
  {
  case STATE_WAKING:
    state = doWaking();
    break;
  case STATE_FLASH:
    state = doFlash();
    break;
  case STATE_SLEEP:
    state = doSleep();
    break;
  case STATE_AWAKE:
    state = doAwake();
    break;
  case STATE_UPDATE:
    jumpToBootloader();
    break;
  default:
    state = STATE_SLEEP;
    break;
  }
}
