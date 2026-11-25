# Example12_PowerSupervisor_Sleep

## What it tests

This example tests the **STM32G030 Power Supervisor Sleep** function.

The STM32G030 power supervisor controls the power to the rest of the Shield: the ESP32-S3, the RockBLOCK and the peripherals. When it is told to sleep, it turns off the AP63357 buck regulator and the LM66200 power switch - **even when the Shield is powered by USB** - so the ESP32-S3 is powered off too. After the sleep duration, the supervisor turns the power back on and the ESP32-S3 starts again from reset.

The supervisor is an I2C peripheral at address **0x49**. It is connected to the main I2C bus (SDA GPIO8, SCL GPIO9) through a PCA9306 (U7), which the supervisor enables whenever it is awake. The registers used here (see [Firmware/STM32G030_Power_Supervisor](../../Firmware/STM32G030_Power_Supervisor) for full details):

| Register | Size | Access | Description |
| :---: | :--- | :--- | :--- |
| 0x00 | 16-bit, MSB first | read-write | Sleep duration in seconds (5 - 43200) |
| 0x01 | 8-bit | read-write | Wake-on-motion: 0x00 disabled, 0x01 enabled |
| 0x02 | 8-bit | read-write | Wake-on-sound: 0x00 disabled, 0x01 enabled |
| 0x04 | 16-bit, MSB first | read-only | Instantaneous MIC ADC reading (12-bit: 0 - 4095) |
| 0x05 | 8-bit | write-only | Write 0x55 to put the supervisor (and the Shield) to sleep |
| 0x07 | 16-bit, MSB first | read-only | Firmware version: MSB is the major version, LSB the minor. 0x0100 is v1.0 |

To write: START, 0x49 + W, register, data bytes, STOP. To read: START, 0x49 + W, register, repeated START, 0x49 + R, 1 or 2 bytes, STOP.

The LSM6DSOX IMU is powered from the supervisor's 3.3V rail, so it stays powered while the Shield sleeps. It is on the supervisor's I2C bus, and the ESP32-S3 reaches it at address **0x6B** through the same PCA9306 (U7). This example puts the IMU into its lowest power state before the sleep (see [The LSM6DSOX IMU](#the-lsm6dsox-imu) below).

## What it does

1. Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed).
2. Configures the TCA9555 so that RGB_R, RGB_G and RGB_B are outputs, driven high: the RGB LED is **White** while the ESP32-S3 is awake. (BUZZER is also an output, driven low, to keep the buzzer quiet.)
3. Reads the supervisor firmware version from register 0x07 and prints it. Firmware older than v1.0 has no register 0x07: it is reported as "older than v1.0". If the read fails, the version is "Unknown".
4. Disables wake-on-motion (register 0x01 = 0x00) and wake-on-sound (register 0x02 = 0x00), and reads them back. Both are saved in the supervisor's flash memory, so they may still be enabled by Example14 or Example15. With them disabled, the Shield wakes only when the 10 seconds have passed.
5. Reads the LSM6DSOX IMU WHO_AM_I register (0x0F, which should be 0x6C) and prints it. Then puts the IMU into its lowest power state: the accelerometer and gyroscope are powered down, and its interrupts are disabled and cleared.
6. Writes 0x000A to supervisor register 0x00 to set the sleep duration to **10 seconds**, and prints whether the write succeeded.
7. Reads register 0x00 back and prints it, to confirm the sleep duration.
8. Every second for 10 seconds, reads the MIC ADC value from register 0x04 and prints it in decimal.
9. Turns the RGB LED off, prints "Going to sleep...", and waits for the print to complete.
10. Writes 0x55 to register 0x05: the supervisor turns off the power for 10 seconds.
11. If the ESP32-S3 is still running one second later, the sleep failed: it prints "Hey! I am still awake!" every second. The code should never reach this point.

## What you should see

```
SparkFun RockBLOCK 9604 Shield - Example12_PowerSupervisor_Sleep
TCA9555 configured. RGB LED is White
Supervisor firmware version: v1.0 (0x0100)
Wake-on-motion (register 0x01) is 0x00 : disabled
Wake-on-sound (register 0x02) is 0x00 : disabled
LSM6DSOX detected (WHO_AM_I = 0x6C)
LSM6DSOX in power-down mode: accelerometer and gyroscope off, interrupts disabled
Sleep duration write (register 0x00 = 0x000A) succeeded
Sleep duration (register 0x00) is 0x000A : 10 seconds
MIC (register 0x04): ...
...
Going to sleep...
```

Then the RGB LED, the SUP LED and the other power LEDs turn off, and the USB serial port disappears because the ESP32-S3 is powered off. After 10 seconds the Shield powers up again and the example runs again from the start: the RGB LED turns White again. Re-open the monitor to see the output.

The sleep duration, wake-on-motion and wake-on-sound are saved in the supervisor's flash memory, so it is kept after the sleep and after a power cycle. When the value changes, the supervisor saves it to flash straight away. It cannot service I2C while the flash is busy (about 20 - 40ms), so the example waits 100ms after each write before the next I2C transaction.

### Notes

* When the power goes off, the USB serial port disappears and the Serial Monitor shows that it has disconnected. When the Shield powers up again, the port comes back. Windows takes a moment to re-detect the port, so the first few lines after each wake may be missed.
* You may occasionally see `E BOD: Brownout detector was triggered` just after "Going to sleep...". This is the ESP32-S3 detecting its 3.3V_A supply collapsing as the supervisor turns the power off. It is expected.
* The first MIC reading after each wake is a little higher than the rest (for example 700 instead of 690). While it sleeps, the supervisor turns the microphone off (unless wake-on-sound is enabled). It powers the microphone again when it wakes, and the first reading is taken while the microphone output is still settling.

## The LSM6DSOX IMU

The IMU keeps its power while the Shield sleeps, so this example puts it into its lowest power state first. This is the same as the interrupt disable in Example15_PowerSupervisor_WakeOnMotion, plus INT2:

* The accelerometer and the gyroscope are powered down (CTRL1_XL and CTRL2_G = 0x00). In power-down mode the LSM6DSOX draws about 3uA (typical).
* No interrupts are routed to INT1 or INT2 (MD1_CFG and MD2_CFG = 0x00), the basic interrupts are disabled (TAP_CFG2 = 0x00) and not latched (TAP_CFG0 = 0x00), and any latched interrupt is cleared by reading WAKE_UP_SRC and ALL_INT_SRC.
* INT1 is set active-low and push-pull (CTRL3_C = 0x64), so the IMU drives INT1 high: inactive for the supervisor's wake-on-motion input. With the default active-high setting, INT1 would be driven low when inactive, and current would flow through any pull-up on the supervisor's IMU_INT1 input.
* The embedded functions, the FIFO and the timestamp counter are not used: they are off at power-on.

If the IMU is not detected, the example prints a warning and carries on: the sleep still works, but the IMU may draw more current. The LSM6DSOX uses its INT1 pin at power-up to choose its interface: if INT1 is high at power-on, only I3C is active, and the IMU does not answer on I2C until it is powered off and on again. Supervisor firmware v1.0 enables a pull-up on its IMU_INT1 input, which could cause this; v1.1 does not. (In practice the IMU's internal pull-down wins against the v1.0 pull-up: see below.) See the Example15_PowerSupervisor_WakeOnMotion README for details.

**Update the supervisor to firmware v1.1 for the lowest sleep current.** When nothing is routed to INT1, the LSM6DSOX does not drive INT1: it connects an internal pull-down instead (PD_DIS_INT1 = 0 in I3C_BUS_AVB, the default). Supervisor firmware v1.0 enables an internal pull-up on its IMU_INT1 input (PA4, U5 pin 11), so the two fight: INT1 sits at about 0.6V, and current flows from the supervisor's 3.3V rail through both resistors. Firmware v1.1 has no pull-up on PA4, so the IMU pull-down holds INT1 at 0V and no current flows. Measured on a test board, during the Example12 sleep (barrel jack, 30V):

| Supervisor firmware | PA4 (INT1) during sleep | Sleep current |
| :---: | :---: | :---: |
| v1.0 | about 0.62V | 98uA |
| v1.1 | 0V | just under 20uA |

Use Example13_PowerSupervisor_Update to update the supervisor to v1.1. (Example15_PowerSupervisor_WakeOnMotion is not affected: it routes the wake-up interrupt to INT1 before the sleep, so the IMU drives INT1 high.)

## Uploading different code

The example runs again after every wake, so the ESP32-S3 is only awake for about 11 seconds at a time: it sleeps, wakes, and sleeps again. To upload different code, either upload during the awake window, or hold the **BOOT** button and press **RESET** to enter download mode. The sleep command is never sent in download mode, so the power stays on.

## How it works

The supervisor registers are accessed with `Wire`: `beginTransmission()`, `write()`, `endTransmission()` to write; and `endTransmission(false)` (repeated start) then `requestFrom(0x49, 1 or 2)` to read. The firmware version is read one byte (the major version) first, so firmware older than v1.0 - which has no register 0x07 - does not hang the I2C bus. The IMU registers are accessed through the SparkFun LSM6DSO library's `readRegister()` and `writeRegister()`. "Waiting for the print to complete" is `Serial.flush()` plus a short delay, so the USB host collects the text before the power goes off.

**USB CDC On Boot** must be **Enabled** in the Arduino IDE Tools menu, so that `Serial` is the USB-C port. Open the Serial Monitor at 115200 baud.

Requires the [SparkFun Qwiic 6DoF LSM6DSO Arduino Library](https://github.com/sparkfun/SparkFun_Qwiic_6DoF_LSM6DSO_Arduino_Library) (the LSM6DSOX has the same register map; it is used for the IMU register access), and the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later.
