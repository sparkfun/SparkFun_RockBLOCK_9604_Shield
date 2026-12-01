# Example23_9604_GNSS_NTRIP_Caster (ESP-IDF)

## What it tests

This example uses the **RockBLOCK 9604 LTE-M (Cat M1)** data connection to receive RTK correction data from an **NTRIP Caster**, and pushes it to an RTK-capable **u-blox GNSS** (e.g. a ZED-F9P or ZED-X20P breakout) connected to one of the Shield's **Qwiic** connectors (J7 or J11). The Shield must be mounted on the RockBLOCK 9604.

It is `Example15_GNSS_NTRIP_Caster_With_Callbacks` from the [SparkFun Iridium 9604 Library](https://github.com/sparkfun/SparkFun_Iridium_9604_Library), adapted for the Shield.

Why an external GNSS? The u-blox M10 GNSS built-in to the Iridium 9604 cannot use RTK corrections: its firmware does not support RTCM.

> **Important:** this example pulls kBytes of correction data from the NTRIP Caster (typically around 1kB per second). Depending on your location and service provider, the data rate may exceed the allowable rates for LTE-M. Worst case, your service provider may throttle or block the connection.

## Starting the 9604

The 9604 is connected and started exactly as in [Example20_9604_NMEA_RMC](../Example20_9604_NMEA_RMC) - see its README for the details:

1. RB_~CHG_EN (GPIO21) is driven **high** (charger off) and the 9604 UART (`UART_NUM_1`) is installed on GPIO17 (TX) / GPIO18 (RX) with a 4096 byte receive buffer, and the internal pull-up on RXD1.
2. VP_EN is driven high (peripheral power), and the e-Paper display is cleared with a full update. All later updates are partial.
3. The TCA9555 is configured without glitches: RGB LED, buzzer, RB_PWR_ON_IN and RB_RESET low, then RB_ISO **low** to connect the RockBLOCK signals.
4. RB_~CHG_EN is driven **low** to enable the supercapacitor charger, and the PWR_ON / RESET pin write callbacks are passed to the library.
5. "Waiting 10 secs" (supercapacitors charging), "Power on 9604" (`modulePowerOn()`, then 5 seconds), "Begin 9604 comms", then `begin()` is retried until the 9604 responds.

Then, for the LTE-M data connection:

6. `setRAT(IRIDIUM_9604_RAT_LTE_CAT_M1)` selects LTE Cat M1. It does nothing if LTE Cat M1 is already selected.
7. "Waiting for LTE": the 9604 has only just been turned on, so the example calls `getOperator()` every 5 seconds - for up to 3 minutes - until the 9604 has registered on the network. The operator name is shown on the e-Paper display. (The library examples assume the 9604 is already registered, and stop if it is not.)
8. The PDP context used by the 9604 internal TCP/IP stack (`AT+UDCONF=19`, normally cid 1) is checked with `getDefaultPDPcontext()` and `getPDPcontextState()`, and activated with `activatePDPcontext()` if needed. The 9604 does not support the SARA-R5 `AT+UPSD` / `AT+UPSDA` data profiles.

The RockBLOCK must have a SIM card with a data plan, and an LTE antenna.

## The Qwiic GNSS

The Qwiic connectors are powered by the 3.3V_P peripheral rail, and their I2C signals connect to the main I2C bus (SDA GPIO8, SCL GPIO9) through a PCA9306 level shifter (U15). Both are enabled by VP_EN - which the example has already driven high for the e-Paper display. The GNSS shares the I2C bus with the TCA9555 (0x20); the GNSS is at the u-blox default address 0x42. The I2C master bus created for the TCA9555 (`I2C_NUM_0`, with the internal pull-ups enabled) is reused for the GNSS: `myGNSS.begin(i2c_bus)`. (The library's `beginGNSS()` creates its own bus - which would fail, because I2C_NUM_0 is already in use.)

## The NTRIP Caster

Set the NTRIP Caster host, port, mount point, user name and password with `idf.py menuconfig`, under **Example Configuration**. The defaults are RTK2Go (`rtk2go.com`, port 2101, mount point `bldr_SparkFun1`), with a blank user name and password. RTK2Go needs your email address as the user name. Other casters:

| Caster | Host | Port | Mount point | User name / password |
| :--- | :--- | :---: | :--- | :--- |
| RTK2Go (free) | rtk2go.com | 2101 | A mount point near you (e.g. `bldr_SparkFun1`) | Your email address / blank |
| Emlid (free) | caster.emlid.com | 2101 | e.g. `MP1979` | From the Emlid web portal |
| Skylark (subscription) | na.skylark.swiftnav.com (North America) or eu.skylark.swiftnav.com (Europe) | 2101 | `CRS` | From your Skylark account |

The user name and password are **never printed**. The server request is not printed either: it contains the credentials, base64 encoded - which is not encryption. Choose a mount point near you: RTK needs the base station to be within a few tens of kilometres.

## What it does

After the start-up above:

1. Sets the socket read callback (`setSocketReadCallbackPlus`) and socket close callback (`setSocketCloseCallback`).
2. Shows "Begin GNSS" and connects to the u-blox GNSS on the Qwiic bus, retrying every second until it responds.
3. Configures the GNSS: UBX + NMEA output and UBX + NMEA + RTCM3 input on I2C, fixed ambiguity mode, 1Hz navigation, GP talker ID, a **GGA** message every 10 seconds, and automatic **NAV-PVT** messages - each with a callback.
4. Shows "Connecting NTRIP" and connects to the caster: opens a TCP socket (`socketOpen`), connects (`socketConnect`), sends the NTRIP request (`GET /mountpoint`, with the credentials if needed) and checks for the `200` reply.
5. From then on:
    * Each time RTCM data arrives (`+UUSORD` URCs), `bufferedPoll()` reads it and the socket read callback pushes it to the GNSS (`pushRawData`).
    * Every 10 seconds, the GGA callback sends the GNSS position to the caster. (Some casters need it; e.g. Skylark.)
    * Each time NAV-PVT arrives (once per second), the latitude, longitude, height, fix type, carrier solution and horizontal accuracy are printed on the console, and shown on the e-Paper display:

```
Lat sDD.DDDDDDD
Lon sDDD.DDDDDDD
hMSL sMMMM.MMM
3D Fixed 14mm
```

where `s` is the sign: ` ` or `-`. The latitude and longitude are in degrees with 7 decimal places. The height is the height above mean sea level (hMSL), in metres. The fix types are 0 (None), 1 (DR - dead reckoning), 2 (2D), 3 (3D), 4 (GNSS+DR) and 5 (Time).

The last line shows, in up to 16 characters:

* The fix type: None, DR, 2D, 3D, G+DR or Time
* The RTK carrier solution: **Float** or **Fixed**. It is left out when there is no RTK solution - e.g. `3D 1.2m`
* The horizontal accuracy estimate: in millimetres below 1m (`14mm`), in metres with one decimal place from 1m to 99.9m (`1.2m`), or `>99m`. (Before the GNSS has a fix, the estimate is very large)

6. If the caster sends no RTCM data for **20 seconds**, or the socket is closed by the caster, the connection is closed. Press any key on the console to close the connection; press a key again to reconnect. The console input is read directly from the USB Serial/JTAG receive FIFO (`usb_serial_jtag_ll_read_rxfifo()`), as in Example06_Serial1Loopback. If the connection attempt fails, the example tries again after 5 seconds.

Watch the **Carrier Solution** on the console: it goes from None (0) to Floating (1) to **Fixed (2)** once the GNSS has enough correction data. The Horizontal Accuracy Estimate drops to a few centimetres (or millimetres) with an RTK fixed solution. The antenna needs a good view of the sky.

## What you should see

```
SparkFun RockBLOCK 9604 Shield - Example23_9604_GNSS_NTRIP_Caster
...
Connected to: <operator>
...
u-blox GNSS connected
...
Connecting to the NTRIP caster...
beginClient: Opening TCP socket
beginClient: Using socket 0
beginClient: Connecting to rtk2go.com on port 2101
beginClient: Connected to rtk2go.com : 2101
beginClient: Requesting NTRIP Data from mount point bldr_SparkFun1
beginClient: Sending credentials (not printed)
beginClient: serverRequest size: 111 of 512 bytes available
beginClient: Sending server request for mount point bldr_SparkFun1
beginClient: server replied with 23 bytes
beginClient: 200 seen!
beginClient: socket now has 0 bytes available
beginClient: Connected to: rtk2go.com
Connected to the NTRIP caster! Press any key to disconnect...
processSocketData: Data received on socket 0. Length is 1024. Pushing it to the GNSS...
Lat:  12.3456789  Long: -123.4567890  Height:  123.456  Fix: 3 (3D)  Carrier Solution: 2 (Fixed)  Horizontal Accuracy Estimate: 14 (mm)
Lat  12.3456789
Lon -123.4567890
hMSL  123.456
3D Fixed 14mm
Pushing GGA to server: $GPGGA,...
```

(The numbers above are only an illustration.)

## How it works

The e-Paper update blocks the main loop for a while. The RTCM data keeps arriving (around 1kB per second), so the 9604 UART has a **4096 byte** receive buffer: it holds the data until `bufferedPoll()` can read it. The GNSS callbacks only copy the NAV-PVT fields; the main loop prints them and updates the display. While the example waits 5 seconds to retry a failed connection, it keeps processing the GNSS and 9604 data.

The credentials are base64 encoded with `mbedtls_base64_encode()`. The credentials, server request and encoded credentials buffers are cleared after the request is sent. The GNSS library and the Iridium 9604 library both have a class called `nmeaMessage`. The Iridium 9604 classes are inside namespace `SparkFun_Iridium_9604`, so the GGA callback uses `::nmeaCallbackDataCommon_t` and `::nmeaMessage` to select the GNSS library's classes.

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper (10x20 font, four lines of 18 characters). Auto-update is turned off, so the four lines are sent to the display with a single partial `update()`.

Uses the [sparkfun/sparkfun_iridium_9604_library](https://components.espressif.com/components/sparkfun/sparkfun_iridium_9604_library), [sparkfun/sparkfun_u-blox_gnss_v4](https://components.espressif.com/components/sparkfun/sparkfun_u-blox_gnss_v4), [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) components.

Build with `idf.py set-target esp32s3`, `idf.py menuconfig` (Example Configuration), then `idf.py build flash monitor`.

**Keep your credentials private:** `idf.py menuconfig` stores them in `sdkconfig`, which is ignored by git in this repo (`idf_examples/.gitignore`). Do not put them in `sdkconfig.defaults` or `main/Kconfig.projbuild`.
