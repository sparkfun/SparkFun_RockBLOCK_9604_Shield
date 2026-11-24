# Example15_PowerSupervisor_WakeOnMotion

## What it tests

This example tests the **STM32G030 Power Supervisor wake-on-motion** function.

The STM32G030 power supervisor controls the power to the rest of the Shield: the ESP32-S3, the RockBLOCK and the peripherals. When it is told to sleep, it turns the power off. It turns the power back on when the sleep duration has passed, or - if wake-on-motion is enabled - when the LSM6DSOX IMU pulls its **INT1** pin low (a falling edge on the supervisor's IMU_INT1 input). The ESP32-S3 then starts again from reset.

The LSM6DSOX (U8) is powered from the supervisor's 3.3V rail, so it keeps running while the Shield sleeps. It is on the supervisor's I2C bus (SDA_ISO / SCL_ISO). The ESP32-S3 reaches it at address **0x6B** through the PCA9306 (U7), which the supervisor enables whenever it is awake.

The supervisor registers used here (see [Firmware/STM32G030_Power_Supervisor](../../Firmware/STM32G030_Power_Supervisor) for full details):

| Register | Size | Access | Description |
| :---: | :--- | :--- | :--- |
| 0x00 | 16-bit, MSB first | read-write | Sleep duration in seconds (5 - 43200) |
| 0x01 | 8-bit | read-write | Wake-on-motion: 0x00 disabled, 0x01 enabled |
| 0x02 | 8-bit | read-write | Wake-on-sound: 0x00 disabled, 0x01 enabled (read only, for a warning) |
| 0x05 | 8-bit | write-only | Write 0x55 to put the supervisor (and the Shield) to sleep |
| 0x07 | 16-bit, MSB first | read-only | Firmware version: MSB is the major version, LSB the minor. 0x0100 is v1.0 |

Registers 0x00 - 0x03 are saved in the supervisor's flash memory. When a value changes, the supervisor saves it straight away. It cannot service I2C while the flash is busy (about 20 - 40ms), so the example waits 100ms after each supervisor write.

## The LSM6DSOX wake-up interrupt

The LSM6DSOX **wake-up** interrupt is its motion detector. It compares the change in acceleration between consecutive samples (the slope filter, or a high-pass filter if SLOPE_FDS = 1) on each axis with the wake-up threshold. When any axis goes above the threshold for the wake-up duration, the wake-up event (WU_IA) is set. The **INT1_WU** bit in **MD1_CFG (5Eh)** routes it to INT1. A steady tilt does not trigger it: only a change in acceleration - a movement, a tap or a knock - does.

(The LSM6DSOX has other motion features - activity / inactivity, significant motion, tilt - but the wake-up event is the simple "has it moved?" detector, and needs no embedded functions.)

The example configures:

| Register | Value | Meaning |
| :--- | :---: | :--- |
| CTRL3_C (12h) | 0x64 | BDU = 1, **H_LACTIVE = 1** (interrupts active-low), PP_OD = 0 (push-pull), IF_INC = 1 |
| CTRL6_C (15h) | 0x10 | XL_HM_MODE = 1: high-performance mode off, so the accelerometer runs in low-power mode at 52Hz |
| CTRL2_G (11h) | 0x00 | Gyroscope powered down |
| CTRL1_XL (10h) | 0x30 | Accelerometer 52Hz, +/-2g |
| WAKE_UP_DUR (5Ch) | 0x00 | WAKE_DUR = 0 (one sample is enough), WAKE_THS_W = 0: 1 LSB = FS_XL / 64 = 31.25mg |
| WAKE_UP_THS (5Bh) | 0x02 | Threshold 2 x 31.25mg = **62.5mg** (`IMU_WAKE_THRESHOLD`) |
| TAP_CFG0 (56h) | 0x41 | INT_CLR_ON_READ = 1, SLOPE_FDS = 0 (slope filter), **LIR = 1** (latched) |
| TAP_CFG2 (58h) | 0x80 | INTERRUPTS_ENABLE = 1 |
| MD1_CFG (5Eh) | 0x20 | **INT1_WU = 1**: the wake-up event drives INT1 |

INT1 must be **active-low** because the supervisor wakes on a falling edge. It is **latched**: it goes low on the first movement and stays low until WAKE_UP_SRC (1Bh) or ALL_INT_SRC (1Ah) is read. The example lets the accelerometer settle for 200ms and clears any latched event before it routes the wake-up to INT1, so INT1 is high when the supervisor goes to sleep. (The supervisor firmware notes that if IMU_INT1 is already low when it goes to sleep, there is no falling edge, and it wakes only on the timer.)

## What it does

1. Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed).
2. Configures the TCA9555 so that RGB_R, RGB_G and RGB_B are outputs: the RGB LED is **Yellow**. (BUZZER is also an output, driven low, to keep the buzzer quiet.)
3. Reads the supervisor firmware version from register 0x07 and prints it.
4. Disables wake-on-motion (register 0x01 = 0x00).
5. Checks the LSM6DSOX WHO_AM_I (0x6C). Disables its interrupts (MD1_CFG, TAP_CFG2 and TAP_CFG0 = 0x00, INT1 still active-low), powers down the accelerometer and gyroscope, and reads WAKE_UP_SRC and ALL_INT_SRC to clear any latched event. INT1 returns high, so the IMU does not hold the supervisor's IMU_INT1 low.
6. Reads register 0x01 back and prints it. It also prints a note if wake-on-sound (register 0x02) is still enabled - for example by Example14 - because then a noise will wake the Shield too.
7. Waits for you to type any key.
8. Configures the LSM6DSOX wake-up interrupt on INT1 (see the table above). Keep the Shield still for this part.
9. Enables wake-on-motion (register 0x01 = 0x01), and reads it back.
10. Sets the sleep duration (register 0x00) to **60 seconds** (0x003C), and reads it back.
11. Turns the RGB LED off, and writes 0x55 to register 0x05: the supervisor turns the power off.
12. If the ESP32-S3 is still running one second later, the sleep failed: it prints "Hey! I am still awake!" every second. The code should never reach this point.

## What you should see

```
SparkFun RockBLOCK 9604 Shield - Example15_PowerSupervisor_WakeOnMotion
TCA9555 configured. RGB LED is Yellow
Supervisor firmware version: v1.0 (0x0100)
LSM6DSOX detected (WHO_AM_I = 0x6C)
LSM6DSOX interrupts disabled and cleared: INT1 is inactive
Wake-on-motion (register 0x01) is 0x00 : disabled
Type any key (then press Enter / Send) to enable wake-on-motion and sleep...
Keep the Shield still...
LSM6DSOX wake-up interrupt on INT1 enabled: 52Hz, threshold 2 x 31.25mg = 62.50mg
Wake-on-motion (register 0x01) is 0x01 : enabled
Sleep duration (register 0x00) is 0x003C : 60 seconds
Going to sleep... Move the Shield to wake it, or wait 60 seconds
```

Then the RGB LED, the SUP LED and the other power LEDs turn off, and the USB serial port disappears because the ESP32-S3 is powered off. **Move or tap the Shield**, and it powers up again straight away. If it is not moved, it powers up after 60 seconds. Either way, the example runs again from the start: it disables wake-on-motion, and waits for you to type a key, so it does not go back to sleep by itself.

## Tips

* Increase `IMU_WAKE_THRESHOLD` if the Shield wakes up by itself (for example from vibration of the desk, or the USB cable moving). Reduce it if a gentle movement does not wake it. Each step is 31.25mg at +/-2g.
* Moving the USB cable moves the Shield too. For a clean test, put the Shield down, type the key without touching it, and wait a few seconds before you pick it up.
* Wake-on-motion and the sleep duration stay set in the supervisor's flash memory until they are changed. The LSM6DSOX keeps its configuration while the supervisor's 3.3V rail is powered. So if other code puts the supervisor to sleep, a movement will still wake the Shield. This example disables wake-on-motion when it starts.
* The LSM6DSOX accelerometer draws a few tens of microamps at 52Hz in low-power mode while the Shield sleeps.

## If the LSM6DSOX is not detected

The LSM6DSOX uses its INT1 pin at power-up to choose its interface: INT1 must be low (or unconnected) during power-on if I2C or SPI is used. If INT1 is high at power-on, only I3C is active, and the IMU will not answer on I2C until it is powered off and on again.

INT1 has an internal pull-down at power-up. On the Shield, INT1 is connected to the supervisor's IMU_INT1 input (PA4). The supervisor and the IMU power up together on the supervisor's 3.3V rail. Supervisor firmware **v1.0** configures PA4 with its internal **pull-up**: if the supervisor turns on its pull-up before the IMU has finished booting, INT1 may be high at power-on. Firmware **v1.1** configures PA4 as an input with no pull-up, so INT1 stays low while the IMU boots. (The example configures INT1 as push-pull, so the IMU drives it high when inactive: no pull-up is needed.)

If this example reports "LSM6DSOX not detected" with firmware v1.0, this is the most likely cause. Update the supervisor to v1.1 (Example13), then disconnect and reconnect the power so the IMU powers up again. It only happens when the supervisor rail is powered up (the batteries / power are connected), not when the Shield wakes from sleep.

## Notes

* When the power goes off, the USB serial port disappears and the Serial Monitor shows that it has disconnected. When the Shield powers up again, the port comes back. Windows takes a moment to re-detect the port, so the first few lines after each wake may be missed.
* The Arduino Serial Monitor sends what you type when you press Enter (or click Send). Any key followed by Enter continues.
* You may occasionally see `E BOD: Brownout detector was triggered` after a wake. This is the ESP32-S3 detecting its 3.3V_A supply collapsing as the supervisor turned the power off. It is expected.

## How it works

The supervisor registers are accessed with `Wire`: `beginTransmission()`, `write()`, `endTransmission()` to write; and `endTransmission(false)` (repeated start) then `requestFrom(0x49, 1 or 2)` to read.

The LSM6DSOX register access uses the [SparkFun Qwiic 6DoF LSM6DSO Arduino Library](https://github.com/sparkfun/SparkFun_Qwiic_6DoF_LSM6DSO_Arduino_Library): `begin(0x6B, Wire)`, `readRegister()` and `writeRegister()`, plus its register names. (The LSM6DSOX has the same register map and WHO_AM_I value as the LSM6DSO.) The library has no wake-up functions, so the wake-up configuration is written register by register. The example checks WHO_AM_I itself, and does not use the library's `softwareReset()`.

The key press is detected with `Serial.available()`. "Waiting for the print to complete" is `Serial.flush()` plus a short delay, so the USB host collects the text before the power goes off.

**USB CDC On Boot** must be **Enabled** in the Arduino IDE Tools menu, so that `Serial` is the USB-C port. Open the Serial Monitor at 115200 baud.

Requires the [SparkFun Qwiic 6DoF LSM6DSO Arduino Library](https://github.com/sparkfun/SparkFun_Qwiic_6DoF_LSM6DSO_Arduino_Library) and the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later.
