# Example11_PHT (ESP-IDF)

## What it does

This example tests the **MS8607** Pressure, Humidity and Temperature (PHT) sensor (U1).

The MS8607 is on the main I2C bus (SDA GPIO8, SCL GPIO9), with the TCA9555. It is two sensors in one package, at two I2C addresses: **0x76** (pressure and temperature) and **0x40** (humidity). It is powered from the 3.3V_A rail, so it is always powered when the ESP32-S3 is.

1. Deselects every device on the shared SPI bus, enables peripheral power (VP_EN) for the e-Paper display and configures the TCA9555, as in Example03.
2. Starts the MS8607: checks it is connected, reads the pressure sensor calibration (PROM), and configures the humidity sensor (12-bit resolution, heater off).
3. Clears the e-Paper display with a **full** update. All later updates are **partial**.
4. **Once per second**, reads the pressure, humidity and temperature, and prints them to the console and to the e-Paper display, then places the display into deep sleep:

```
P: PPPP.PPP mbar
H: HH %RH
T: sTT.T degC
```

`s` is the sign: nothing, or `-`. The values are not zero-padded. The MS8607 pressure resolution is 0.01 mbar, so the third decimal place is always 0. The humidity is rounded to the nearest whole %RH and limited to 0 - 100 %RH. The temperature is rounded to 0.1 degC (small negative values print as `0.0`, not `-0.0`). The three lines are at the top of the display; the fourth line is blank, and separates the readings on the console.

If a reading fails, a warning is printed and the example tries again one second later.

## How it works

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper (10x20 font, four lines of 18 characters). Auto-update is turned off, so the four lines are sent to the display with a single partial `update()`.

There is no MS8607 component in the ESP Component Registry, so this example includes simple functions to configure and read the sensor with the ESP-IDF I2C master driver: see `main/ms8607.h` and `main/ms8607.c`. The commands, timings, CRC checks and compensation are from the MS8607 datasheet, and match the SparkFun PHT MS8607 Arduino Library.

* `ms8607_init()` adds both sensors to the I2C bus (400kHz), resets them, reads and CRC-checks the pressure / temperature calibration PROM, and sets the humidity sensor to 12-bit resolution with the heater off.
* `ms8607_read()` runs a temperature and a pressure conversion (OSR 8192, 18ms each) and applies the first and second order compensation, then runs a 12-bit humidity conversion (16ms) and checks its CRC.

Uses the [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) components.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
