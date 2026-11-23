# Example08_QwiicGNSS

## What it does

This example tests the Qwiic I2C bus and the two Qwiic connectors (J7 and J11). Connect a u-blox GNSS module (for example a SparkFun MAX-M10S or ZED-F9P breakout) to either Qwiic connector.

1. Deselects every device on the shared SPI bus, enables peripheral power (VP_EN) and configures the TCA9555, as in Example03.
2. Clears the e-Paper display with a **full** update. All later updates are **partial**.
3. Connects to the GNSS (I2C address 0x42) and enables periodic ("automatic") **NAV-PVT** messages.
4. Each time a NAV-PVT message arrives (normally once per second), prints the time, date, latitude, longitude and altitude to the console and to the e-Paper display, then places the display into deep sleep:

```
HH:MM:SS YY/MM/DD
Lat sDD.DDDDDDDD
Lon sDDD.DDDDDDDD
Alt sMMMM.MMM
```

`s` is the sign (space or `-`). The altitude is the height above mean sea level, in metres. The time and date are zero-padded; the latitude, longitude and altitude are not. NAV-PVT latitude and longitude have a resolution of 1e-7 degrees, so the 8th decimal place is always 0. Until the GNSS has a fix, the latitude and longitude are zero, the altitude is a small fixed value (for example `-17.000`), and the time and date are not valid: they start from the GNSS default (for example `00:00:05 26/08/23`) and correct themselves once the GNSS has received the time from the satellites.

If the GNSS is not detected, it prints "u-blox GNSS not detected at default I2C address. Retrying..." every second.

## How it works

The Qwiic connectors are powered by the 3.3V_P peripheral rail. Their SDA_QWIIC and SCL_QWIIC signals connect to the main I2C bus (SDA GPIO8, SCL GPIO9) through a PCA9306 level shifter (U15), which is enabled by VP_EN. So VP_EN must be high for both the Qwiic power and the I2C connection. The GNSS shares the bus with the TCA9555.

The GNSS code is based on the GNSS v4 library's PeriodicExample1, using NAV-PVT instead of NAV-HPPOSLLH. `setAutoUBX("NAV", "PVT")` tells the GNSS to send NAV-PVT once per navigation interval. `getNAVPVT()` does not poll: it returns true once when a fresh message has arrived, and the fields are read inside that `if` with `getHour()`, `getLatitude()`, `getAltitudeMSL()` and so on.

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper (10x20 font, four lines of 18 characters). Auto-update is turned off, so the four lines are sent to the display with a single partial `update()`.

Requires the [SparkFun u-blox GNSS v4 Library](https://github.com/sparkfun/SparkFun_u-blox_GNSS_v4) v4.1.0 or later, the [SparkFun SSD168x Library](https://github.com/sparkfun/SparkFun_SSD168x_Library) and the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later.
