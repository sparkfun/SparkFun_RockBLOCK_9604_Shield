# Example12_PowerSupervisor_Sleep (ESP-IDF)

## What it tests

This example tests the **STM32G030 Power Supervisor Sleep** function.

The STM32G030 power supervisor controls the power to the rest of the Shield: the ESP32-S3, the RockBLOCK and the peripherals. When it is told to sleep, it turns off the AP63357 buck regulator and the LM66200 power switch - **even when the Shield is powered by USB** - so the ESP32-S3 is powered off too. After the sleep duration, the supervisor turns the power back on and the ESP32-S3 starts again from reset.

The supervisor is an I2C peripheral at address **0x49**. It is connected to the main I2C bus (SDA GPIO8, SCL GPIO9) through a PCA9306 (U7), which the supervisor enables whenever it is awake. The registers used here (see [Firmware/STM32G030_Power_Supervisor](../../Firmware/STM32G030_Power_Supervisor) for full details):

| Register | Size | Access | Description |
| :---: | :--- | :--- | :--- |
| 0x00 | 16-bit, MSB first | read-write | Sleep duration in seconds (5 - 43200) |
| 0x04 | 16-bit, MSB first | read-only | Instantaneous MIC ADC reading (12-bit: 0 - 4095) |
| 0x05 | 8-bit | write-only | Write 0x55 to put the supervisor (and the Shield) to sleep |

To write: START, 0x49 + W, register, data bytes, STOP. To read: START, 0x49 + W, register, repeated START, 0x49 + R, 1 or 2 bytes, STOP.

## What it does

1. Drives VP_EN low to disable the 3.3V_P peripheral power (it is not needed).
2. Configures the TCA9555 so that RGB_R, RGB_G and RGB_B are outputs, driven high: the RGB LED is **White** while the ESP32-S3 is awake. (BUZZER is also an output, driven low, to keep the buzzer quiet.)
3. Writes 0x000A to supervisor register 0x00 to set the sleep duration to **10 seconds**, and prints whether the write succeeded.
4. Reads register 0x00 back and prints it, to confirm the sleep duration.
5. Every second for 10 seconds, reads the MIC ADC value from register 0x04 and prints it in decimal.
6. Turns the RGB LED off, prints "Going to sleep...", and waits for the print to complete.
7. Writes 0x55 to register 0x05: the supervisor turns off the power for 10 seconds.
8. If the ESP32-S3 is still running one second later, the sleep failed: it prints "Hey! I am still awake!" every second. The code should never reach this point.

## What you should see

```
SparkFun RockBLOCK 9604 Shield - Example12_PowerSupervisor_Sleep
TCA9555 configured. RGB LED is White
Sleep duration write (register 0x00 = 0x000A) succeeded
Sleep duration (register 0x00) is 0x000A : 10 seconds
MIC (register 0x04): ...
...
Going to sleep...
```

Then the RGB LED, the SUP LED and the other power LEDs turn off, and the USB serial port disappears because the ESP32-S3 is powered off. After 10 seconds the Shield powers up again and the example runs again from the start: the RGB LED turns White again. Restart the monitor (`idf.py -p PORT monitor`) to see the output.

The sleep duration is saved in the supervisor's flash memory, so it is kept after the sleep and after a power cycle. When the value changes, the supervisor saves it to flash straight away. It cannot service I2C while the flash is busy (about 20 - 40ms), so the example waits 100ms after each write before the next I2C transaction.

### Notes

* When the power goes off, the USB serial port disappears and `idf.py monitor` shows `--- Error: ClearCommError failed ...` and `--- Waiting for the device to reconnect...`. This is expected. The monitor reconnects by itself when the Shield powers up again. Windows takes a moment to re-detect the port, so the boot messages and the first few lines after each wake are usually missed.
* You may occasionally see `E BOD: Brownout detector was triggered` just after "Going to sleep...". This is the ESP32-S3 detecting its 3.3V_A supply collapsing as the supervisor turns the power off. It is expected.
* The first MIC reading after each wake is a little higher than the rest (for example 700 instead of 690). While it sleeps, the supervisor turns the microphone off (unless wake-on-sound is enabled). It powers the microphone again when it wakes, and the first reading is taken while the microphone output is still settling.

## Uploading different code

The example runs again after every wake, so the ESP32-S3 is only awake for about 11 seconds at a time: it sleeps, wakes, and sleeps again. To upload different code, either upload during the awake window, or hold the **BOOT** button and press **RESET** to enter download mode. The sleep command is never sent in download mode, so the power stays on.

## How it works

The supervisor is added to the I2C master bus as a device at 100kHz. Registers are written with `i2c_master_transmit()` and read with `i2c_master_transmit_receive()` (register, repeated start, 2-byte read). "Waiting for the print to complete" is `fflush(stdout)` plus `fsync()` and a short delay, so the USB host collects the text before the power goes off.

Uses the [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) component.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
