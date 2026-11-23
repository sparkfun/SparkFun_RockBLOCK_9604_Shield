# Example10_SPIGNSS (ESP-IDF)

## What it does

This example replicates Example08_QwiicGNSS, but with the u-blox GNSS connected to the shared **SPI** bus through the 7-way JST SPI connector (**J13**) instead of Qwiic / I2C. It tests the SPI connector and its chip selects.

| J13 pin | Signal | ESP32-S3 GPIO | Connect to GNSS |
| :---: | :--- | :---: | :--- |
| 1 | VCC (3.3V_P by default; JP9 "VS" selects 5V) | - | 3V3 (or 5V) |
| 2 | SCLK | 12 | SCK |
| 3 | POCI (MISO) | 13 | POCI (MISO) |
| 4 | PICO (MOSI) | 11 | PICO (MOSI) |
| 5 | EXT_CS_1 | 1 | CS (default) |
| 6 | EXT_CS_2 | 2 | CS (if `GNSS_CS` is changed) |
| 7 | GND | - | GND |

The GNSS chip select is set by the `GNSS_CS` `#define`. It defaults to EXT_CS_1. Change it to EXT_CS_2 to test the second chip select.

The u-blox module must have an SPI interface (the MAX-M10S does not; the ZED-F9P does) and must be in SPI mode: its D_SEL pin must be low. On SparkFun breakouts this is usually done by closing the "SPI" jumper.

1. Deselects every device on the shared SPI bus, enables peripheral power (VP_EN) for the e-Paper display and J13, and configures the TCA9555, as in Example03.
2. Clears the e-Paper display with a **full** update. All later updates are **partial**.
3. Connects to the GNSS on SPI (mode 0, 4MHz), using `GNSS_CS`.
4. Turns NMEA output off on the GNSS SPI port, so only UBX messages are sent. This is a RAM-only change: it is lost when the GNSS is powered off.
5. Enables periodic ("automatic") **NAV-PVT** messages.
6. Each time a NAV-PVT message arrives (normally once per second), prints the time, date, latitude, longitude and altitude to the console and to the e-Paper display, then places the display into deep sleep:

```
HH:MM:SS YY/MM/DD
Lat sDD.DDDDDDDD
Lon sDDD.DDDDDDDD
Alt sMMMM.MMM
```

`s` is the sign (space or `-`). The altitude is the height above mean sea level, in metres. The time and date are zero-padded; the latitude, longitude and altitude are not. NAV-PVT latitude and longitude have a resolution of 1e-7 degrees, so the 8th decimal place is always 0. Until the GNSS has a fix, the latitude and longitude are zero, the altitude is a small fixed value (for example `-17.000`), and the time and date are not valid: they start from the GNSS default and correct themselves once the GNSS has received the time from the satellites.

If the GNSS is not detected, it prints "u-blox GNSS not detected on SPI ..." every second. Check the connections, `GNSS_CS`, and that the GNSS is in SPI mode.

## How it works

The GNSS and the e-Paper display share the SPI bus (SCLK GPIO12, PICO GPIO11, POCI GPIO13). Each has its own chip select. Both are powered by the 3.3V_P peripheral rail.

The GNSS code is based on the GNSS v4 library's PeriodicExample1, using NAV-PVT instead of NAV-HPPOSLLH. `setAutoUBX("NAV", "PVT")` tells the GNSS to send NAV-PVT once per navigation interval on the port the library is using (SPI). The GNSS holds the data in its SPI transmit buffer until the ESP32-S3 reads it. `getNAVPVT()` does not poll: it returns true once when a fresh message has arrived, and the fields are read inside that `if` with `getHour()`, `getLatitude()`, `getAltitudeMSL()` and so on.

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper (10x20 font, four lines of 18 characters). Auto-update is turned off, so the four lines are sent to the display with a single partial `update()`.

The SPI bus (`SPI2_HOST`) is initialized once with `spi_bus_initialize()`. The e-Paper display and the GNSS are each added to it as a separate device by their libraries. The GNSS uses the library's `SFE_UBLOX_GNSS_SPI` class: `myGNSS.begin(SPI2_HOST, GNSS_CS, 4000000)`.

Uses the [sparkfun/sparkfun_u-blox_gnss_v4](https://components.espressif.com/components/sparkfun/sparkfun_u-blox_gnss_v4), [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) components.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
