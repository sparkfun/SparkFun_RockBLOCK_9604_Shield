# Example02_Beep (ESP-IDF)

## What it does

1. Drives **EXT_CS_1** (GPIO1) and **EXT_CS_2** (GPIO2) high to deselect any devices on the JST SPI connector.
2. Drives **VP_EN** (GPIO4) high to enable the 3.3V_P peripheral power zone.
3. Starts the I2C bus (SDA GPIO8, SCL GPIO9) and checks that the TCA9555 port expander responds at address 0x20.
4. Sets **BUZZER** (P10), **RGB_R** (P14), **RGB_G** (P15) and **RGB_B** (P13) to outputs, all driven low, and leaves all other expander pins as inputs.
5. Measures how long one I2C write to the TCA9555 takes and prints it, along with the highest note that can be bit-banged reliably.
6. Plays a three note Doh-Ray-Me tune (C6, D6, E6), 0.5 seconds per note, then stays silent for 3.5 seconds. The 5 second cycle repeats forever. After each tune, the target and achieved frequency of each note is printed with the I2C write timing.

## How it works

The buzzer (BZ1) is a passive (magnetic) buzzer with no internal oscillator: driving it high only makes a click. To make a tone it needs a square wave at the note frequency. It is powered by the 3.3V_P peripheral rail, which is why VP_EN must be high. An AO3404A N-channel MOSFET (Q2) switches the low side of the buzzer, and the TCA9555 BUZZER pin drives the MOSFET gate.

The BUZZER pin is on the port expander, not on an ESP32-S3 GPIO, so the hardware PWM peripherals cannot drive it. Instead, the example bit-bangs the pin over I2C: every edge of the square wave is one I2C write to the TCA9555 Output Port register. The edges are scheduled from a microsecond timer, and each write waits until its edge is due. That way the I2C write time does not set the pitch, as long as one write takes less than half a period (about 380 µs for E6). If a write overruns the next edge, the edge is counted as **late** and the schedule re-synchronises. Lots of late edges mean the note is too high to bit-bang. Use the C5-E5 frequencies in the code comments for a lower tune.

The buzzer is always switched off at the end of each note, so no DC is left flowing through the coil.

Each edge is one call to `esp_io_expander_set_level` from the [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) component. The component caches the direction and output registers, so each call is a single I2C write. The timing uses `esp_timer_get_time()`.

Creating the expander handle resets the TCA9555 to its defaults (all inputs, outputs all-high). The component only lets you set the level of a pin once it is an output, so the buzzer may click and the LED may flash briefly at start-up.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
