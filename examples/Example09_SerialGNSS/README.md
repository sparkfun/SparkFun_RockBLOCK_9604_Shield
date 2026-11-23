# Example09_SerialGNSS

## What it does

This example replicates Example08_QwiicGNSS, but with the u-blox GNSS connected to **UART0 / Serial1** (the 4-way JST connector, J12) instead of Qwiic / I2C. It tests the TXD0 and RXD0 signals with real traffic.

| J12 pin | Signal | ESP32-S3 GPIO | Connect to GNSS |
| :---: | :--- | :---: | :--- |
| 1 | VCC (3.3V_A by default; JP8 "VU" selects 5V) | - | 3V3 (or 5V) |
| 2 | TXD0 | 43 | RX |
| 3 | RXD0 | 44 | TX |
| 4 | GND | - | GND |

1. Deselects every device on the shared SPI bus, enables peripheral power (VP_EN) for the e-Paper display and configures the TCA9555, as in Example03.
2. Clears the e-Paper display with a **full** update. All later updates are **partial**.
3. Starts Serial1 on GPIO43 / GPIO44 at **38400** baud (the default for u-blox X20, F9 and M10 modules - change `GNSS_BAUD` if needed), and connects to the GNSS.
4. Turns NMEA output off on the GNSS UART1, so only UBX messages are sent. This is a RAM-only change: it is lost when the GNSS is powered off.
5. Enables periodic ("automatic") **NAV-PVT** messages.
6. Each time a NAV-PVT message arrives (normally once per second), prints the time, date, latitude, longitude and altitude to the console and to the e-Paper display, then places the display into deep sleep:

```
HH:MM:SS YY/MM/DD
Lat sDD.DDDDDDDD
Lon sDDD.DDDDDDDD
Alt sMMMM.MMM
```

`s` is the sign (space or `-`). The altitude is the height above mean sea level, in metres. The time and date are zero-padded; the latitude, longitude and altitude are not. NAV-PVT latitude and longitude have a resolution of 1e-7 degrees, so the 8th decimal place is always 0. Until the GNSS has a fix, the latitude and longitude are zero, the altitude is a small fixed value (for example `-17.000`), and the time and date are not valid: they start from the GNSS default and correct themselves once the GNSS has received the time from the satellites.

If the GNSS is not detected, it prints "u-blox GNSS not detected on ..." every second. Check the baud rate, and that GNSS TX goes to RXD0 and GNSS RX goes to TXD0.

## How it works

The GNSS code is based on the GNSS v4 library's PeriodicExample1, using NAV-PVT instead of NAV-HPPOSLLH. `setAutoUBX("NAV", "PVT")` tells the GNSS to send NAV-PVT once per navigation interval on the port the library is using (UART1). `getNAVPVT()` does not poll: it returns true once when a fresh message has arrived, and the fields are read inside that `if` with `getHour()`, `getLatitude()`, `getAltitudeMSL()` and so on.

The UART receive buffer is 2048 bytes. The e-Paper update blocks the main loop for a while, and the large buffer holds the GNSS data until the loop can read it.

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper (10x20 font, four lines of 18 characters). Auto-update is turned off, so the four lines are sent to the display with a single partial `update()`.

In Arduino terms, `Serial` is the native USB port and `Serial1` is the UART on J12. `Serial1` is started with `Serial1.setRxBufferSize(2048)` then `Serial1.begin(38400, SERIAL_8N1, 44, 43)`, because on the ESP32-S3 it defaults to other pins. The GNSS uses the library's `SFE_UBLOX_GNSS_SERIAL` class: `myGNSS.begin(Serial1)`.

**USB CDC On Boot** must be **Enabled** in the Arduino IDE Tools menu, so that `Serial` is the USB-C port. Open the Serial Monitor at 115200 baud.

Requires the [SparkFun u-blox GNSS v4 Library](https://github.com/sparkfun/SparkFun_u-blox_GNSS_v4) v4.1.0 or later, the [SparkFun SSD168x Library](https://github.com/sparkfun/SparkFun_SSD168x_Library) and the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later.
