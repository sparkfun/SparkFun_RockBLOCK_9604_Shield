# Example14_PowerSupervisor_WakeOnSound

## What it tests

This example tests the **STM32G030 Power Supervisor wake-on-sound** function.

The STM32G030 power supervisor controls the power to the rest of the Shield: the ESP32-S3, the RockBLOCK and the peripherals. When it is told to sleep, it turns the power off. It turns the power back on when the sleep duration has passed, or - if wake-on-sound is enabled - when the MEMS microphone signal goes **above the MIC threshold**. The ESP32-S3 then starts again from reset.

The supervisor is an I2C peripheral at address **0x49**. It is connected to the main I2C bus (SDA GPIO8, SCL GPIO9) through a PCA9306 (U7), which the supervisor enables whenever it is awake. The registers used here (see [Firmware/STM32G030_Power_Supervisor](../../Firmware/STM32G030_Power_Supervisor) for full details):

| Register | Size | Access | Description |
| :---: | :--- | :--- | :--- |
| 0x00 | 16-bit, MSB first | read-write | Sleep duration in seconds (5 - 43200) |
| 0x02 | 8-bit | read-write | Wake-on-sound: 0x00 disabled, 0x01 enabled |
| 0x03 | 16-bit, MSB first | read-write | MIC threshold (12-bit: 0 - 4095). The supervisor wakes when the MIC reading is above it |
| 0x04 | 16-bit, MSB first | read-only | Instantaneous MIC ADC reading (12-bit: 0 - 4095) |
| 0x05 | 8-bit | write-only | Write 0x55 to put the supervisor (and the Shield) to sleep |
| 0x07 | 16-bit, MSB first | read-only | Firmware version: MSB is the major version, LSB the minor. 0x0100 is v1.0 |

Registers 0x00, 0x02 and 0x03 are saved in the supervisor's flash memory, so they are kept after a sleep and after a power cycle.

The LSM6DSOX IMU is powered from the supervisor's 3.3V rail, so it stays powered while the Shield sleeps. It is on the supervisor's I2C bus, and the ESP32-S3 reaches it at address **0x6B** through the same PCA9306 (U7). This example puts the IMU into its lowest power state before the sleep (see [The LSM6DSOX IMU](#the-lsm6dsox-imu) below).

## What it does

1. Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed).
2. Configures the TCA9555 so that RGB_R, RGB_G and RGB_B are outputs: the RGB LED is **Cyan**. (BUZZER is also an output, driven low, to keep the buzzer quiet.)
3. Reads the supervisor firmware version from register 0x07 and prints it. Firmware older than v1.0 has no register 0x07: it is reported as "older than v1.0". If the read fails, the version is "Unknown".
4. Disables wake-on-sound (register 0x02 = 0x00), and reads it back. Wake-on-sound is saved in the supervisor's flash memory, so it is still enabled if the previous run was woken by sound. It stays disabled while the example samples the MIC, and is only enabled again just before the sleep.
5. Reads the LSM6DSOX IMU WHO_AM_I register (0x0F, which should be 0x6C) and prints it. Then puts the IMU into its lowest power state: the accelerometer and gyroscope are powered down, and its interrupts are disabled and cleared.
6. At about 10Hz, reads the MIC level from register 0x04. Prints the instantaneous level, plus the **average** and **peak** levels over the previous 100 samples (about 10 seconds). It keeps sampling until you type any key.
7. Sets the MIC threshold (register 0x03) to **average + 10 x (peak - average)**, and reads it back. For example, an average of 1000 and a peak of 1100 gives a threshold of 2000. The multiplier is `THRESHOLD_MULTIPLIER` in the code. The threshold is limited to 4095.
8. Enables wake-on-sound (register 0x02 = 0x01), and reads it back.
9. Sets the sleep duration (register 0x00) to **60 seconds** (0x003C), and reads it back.
10. Turns the RGB LED off, and writes 0x55 to register 0x05: the supervisor turns the power off.
11. If the ESP32-S3 is still running one second later, the sleep failed: it prints "Hey! I am still awake!" every second. The code should never reach this point.

## What you should see

```
SparkFun RockBLOCK 9604 Shield - Example14_PowerSupervisor_WakeOnSound
TCA9555 configured. RGB LED is Cyan
Supervisor firmware version: v1.0 (0x0100)
Wake-on-sound (register 0x02) is 0x00 : disabled
LSM6DSOX detected (WHO_AM_I = 0x6C)
LSM6DSOX in power-down mode: accelerometer and gyroscope off, interrupts disabled
Sampling the MIC. Type any key (then press Enter / Send) to set the threshold and sleep...
MIC:  690   Average:  690   Peak:  690   (1 samples)
MIC:  688   Average:  689   Peak:  690   (2 samples)
...
MIC:  691   Average:  689   Peak:  702   (100 samples)
Average: 689   Peak: 702   Threshold: 689 + (10 x (702 - 689)) = 819
MIC threshold (register 0x03) is 0x0333 : 819
Wake-on-sound (register 0x02) is 0x01 : enabled
Sleep duration (register 0x00) is 0x003C : 60 seconds
Going to sleep... Make a noise to wake the Shield, or wait 60 seconds
```

(The MIC numbers above are only an illustration.)

Then the RGB LED, the SUP LED and the other power LEDs turn off, and the USB serial port disappears because the ESP32-S3 is powered off. **Clap, or tap the Shield**, and it powers up again straight away. If there is no sound, it powers up after 60 seconds. Either way, the example runs again from the start: it disables wake-on-sound, and waits for you to type a key, so it does not go back to sleep by itself.

## Tips

* Keep the room quiet while the example samples the MIC. The threshold is set from the background level: any noise while sampling raises the peak, and so the threshold. Let the example run for at least 10 seconds (100 samples) before you type a key, so the average and peak cover the full window.
* The MIC is read at only 10Hz here, while the supervisor checks it continuously during sleep (about 38,000 samples per second). Short spikes which the 10Hz samples miss can still go over the threshold. That is why the threshold is set well above the measured peak. If the Shield wakes up by itself straight away, make the room quieter and try again, or increase `THRESHOLD_MULTIPLIER`. If it does not wake when you clap, reduce it.
* The supervisor cannot tell the ESP32-S3 why it woke up. If the Shield powers up before the 60 seconds have passed, it was woken by sound.
* Wake-on-sound, the MIC threshold and the sleep duration stay set in the supervisor's flash memory until they are changed, so they also apply when the ESP32-S3 runs other code and puts the supervisor to sleep. This example disables wake-on-sound when it starts. If you upload other code after the Shield has been woken by sound, wake-on-sound is still enabled: write 0x00 to register 0x02 to disable it. (Example12 does this.)
* With wake-on-sound enabled, the supervisor uses a low-power sleep mode in which its ADC keeps running. This draws more current than the sleep without wake-on-sound (see the implementation notes in the supervisor firmware).

### Notes

* When the power goes off, the USB serial port disappears and the Serial Monitor shows that it has disconnected. When the Shield powers up again, the port comes back. Windows takes a moment to re-detect the port, so the first few lines after each wake may be missed.
* The Arduino Serial Monitor sends what you type when you press Enter (or click Send). Any key followed by Enter stops the sampling.
* You may occasionally see `E BOD: Brownout detector was triggered` after a wake. This is the ESP32-S3 detecting its 3.3V_A supply collapsing as the supervisor turned the power off. It is expected.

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

## How it works

The supervisor registers are accessed with `Wire`: `beginTransmission()`, `write()`, `endTransmission()` to write; and `endTransmission(false)` (repeated start) then `requestFrom(0x49, 1 or 2)` to read. The firmware version is read one byte (the major version) first, so firmware older than v1.0 - which has no register 0x07 - does not hang the I2C bus. The IMU registers are accessed through the SparkFun LSM6DSO library's `readRegister()` and `writeRegister()`.

When registers 0x00 - 0x03 change, the supervisor saves them to flash straight away. It cannot service I2C while the flash is busy (about 20 - 40ms), so the example waits 100ms after each write before the next I2C transaction.

The last 100 MIC samples are kept in a circular buffer. A running sum gives the average, and the peak is the highest sample in the buffer.

The key press is detected with `Serial.available()`. "Waiting for the print to complete" is `Serial.flush()` plus a short delay, so the USB host collects the text before the power goes off.

**USB CDC On Boot** must be **Enabled** in the Arduino IDE Tools menu, so that `Serial` is the USB-C port. Open the Serial Monitor at 115200 baud.

Requires the [SparkFun Qwiic 6DoF LSM6DSO Arduino Library](https://github.com/sparkfun/SparkFun_Qwiic_6DoF_LSM6DSO_Arduino_Library) (the LSM6DSOX has the same register map; it is used for the IMU register access), and the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later.
