# Example11_PHT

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

The sensor is read with the [SparkFun PHT MS8607 Arduino Library](https://github.com/sparkfun/SparkFun_PHT_MS8607_Arduino_Library): `begin(Wire)`, `set_humidity_resolution(MS8607_humidity_resolution_12b)` and `disable_heater()` in `setup()`, then `read_temperature_pressure_humidity()` once per second. That reads all three values in one measurement. (`getPressure()`, `getTemperature()` and `getHumidity()` can be used instead, but each starts a new measurement if its value has already been read.)

**USB CDC On Boot** must be **Enabled** in the Arduino IDE Tools menu, so that `Serial` is the USB-C port. Open the Serial Monitor at 115200 baud.

Requires the [SparkFun PHT MS8607 Arduino Library](https://github.com/sparkfun/SparkFun_PHT_MS8607_Arduino_Library) v1.0.5 or later, the [SparkFun SSD168x Library](https://github.com/sparkfun/SparkFun_SSD168x_Library) and the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later.
