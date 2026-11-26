# Example20_9604_NMEA_RMC (ESP-IDF)

## What it tests

This example tests communication with the **RockBLOCK 9604**. The Shield must be mounted on the RockBLOCK 9604.

It is a hybrid of Example09_SerialGNSS and `NMEA_Example1_Callback_RMC` from the [SparkFun Iridium 9604 Library](https://github.com/sparkfun/SparkFun_Iridium_9604_Library). The ESP32-S3 talks to the 9604 on UART1 ("Serial1"), through the 74CBTLV1G125 bus switches which are enabled by RB_ISO:

| Signal | ESP32-S3 GPIO | Bus switch | RockBLOCK |
| :--- | :---: | :---: | :--- |
| TXD1 | 17 | U2 | TXDI (9604 data in) |
| RXD1 | 18 | U16 | RXDO (9604 data out) |
| RB_~CHG_EN | 21 | - | Supercapacitor charger enable (active low) |

The 9604 has a built-in GNSS. The library turns it on (`AT+UGPS`) and enables the NMEA **RMC** message as an Unsolicited Result Code (`AT+UGNMEA="RMC",1,2`), so the 9604 sends `+UUGNMEA: "$GNRMC,..."` once per second. The library calls a callback each time an RMC message arrives, and the callback extracts the fields by name.

## What it does

1. Drives RB_~CHG_EN (GPIO21) **high** to disable the RockBLOCK supercapacitor charger.
2. Starts the 9604 UART straight away, so TXD1 (RB_TXDI) idles high from the start - not low (undriven) during the wait for the supercapacitors to charge.
3. Deselects every device on the shared SPI bus and drives VP_EN high to enable peripheral power for the e-Paper display.
4. Waits 1 second, then prints the welcome message.
5. Clears the e-Paper display with a **full** update. All later updates are **partial**.
6. Configures the TCA9555 port expander. Each pin's level is set **before** it is made an output, so it does not glitch high:
    * RGB_R, RGB_G, RGB_B and BUZZER: outputs, low (RGB LED and buzzer off).
    * RB_PWR_ON_IN (P11): output, low. Driving it high would toggle the 9604 power.
    * RB_RESET (P12): output, low. Driving it high would reset the 9604.
    * RB_ISO (P16): output, **low** - this connects the RockBLOCK 9604 signals to the ESP32-S3.
7. Drives RB_~CHG_EN **low** to enable the RockBLOCK supercapacitor charger.
8. Passes the PWR_ON and RESET pin write callbacks to the library (see [Power and reset callbacks](#power-and-reset-callbacks)).
9. Prints "Waiting 10 secs" on the e-Paper display and the console, and waits **10 seconds** for the RockBLOCK supercapacitors to charge.
10. Prints "Power on 9604" on the e-Paper display and the console, calls `modulePowerOn()` to pulse the 9604 PWR_ON pin (see [Turning the 9604 on](#turning-the-9604-on)), and waits **5 seconds** for the 9604 to start.
11. Prints "Begin 9604 comms" on the e-Paper display and the console.
12. Tries to begin communication with the 9604 at 115200 baud, printing each attempt, until the 9604 responds. After a failed attempt it waits 1 second before the next. After every **10** failed attempts, it calls `modulePowerOn()` again and waits 5 seconds - in case the supercapacitors were not charged when PWR_ON was first pulsed.
13. Turns the 9604 GNSS on, enables the RMC message as a URC, and registers the RMC callback.
14. Each time an RMC message arrives (once per second), prints the RMC status, then the time, date, latitude and longitude, to the console and to the e-Paper display:

```
HH:MM:SS
YYYY/MM/DD
Lat DD.DDDDDDD N
Lon DDD.DDDDDDD E
```

The time and date are UTC, and zero-padded. The latitude and longitude are in degrees with 7 decimal places, not zero-padded, followed by `N` or `S` and `E` or `W`.

If any of the RMC time, date, latitude or longitude fields are empty, `--:--:--`, `----/--/--`, `Lat No Fix` or `Lon No Fix` is shown instead. Until the GNSS has a fix, the RMC status is `V` and the latitude and longitude are empty; the time and date may also be empty at first.

## What you should see

```
I (1125) Example20_9604_NMEA_RMC: SparkFun RockBLOCK 9604 Shield - Example20_9604_NMEA_RMC
I (...) Example20_9604_NMEA_RMC: e-Paper begin success
I (...) Example20_9604_NMEA_RMC: TCA9555 configured. RockBLOCK signals connected
I (...) Example20_9604_NMEA_RMC: RockBLOCK supercapacitor charger enabled
Waiting 10 secs
Power on 9604
Begin 9604 comms
I (...) Example20_9604_NMEA_RMC: Begin attempt 1...
W (...) Example20_9604_NMEA_RMC: No response from the 9604. Retrying...
...
I (...) Example20_9604_NMEA_RMC: Begin attempt 5...
I (...) Example20_9604_NMEA_RMC: Iridium 9604 connected!
I (...) Example20_9604_NMEA_RMC: Waiting for NMEA RMC messages...

RMC status: V (no fix)
12:34:56
2026/11/25
Lat No Fix
Lon No Fix
...
RMC status: A (valid fix)
12:35:41
2026/11/25
Lat 12.3456789 N
Lon 123.4567890 W
```

(The numbers above are only an illustration.)

## Notes

* Each begin attempt is a single, quick test at 115200 baud (the 9604 default): the library object is created with `maxInitTries = 0`. With the default (9), a failed `begin()` can take minutes while the library tries other baud rates - and, because the library has a PWR_ON callback, it would also try power-cycling the 9604 (`powerOff()` then `powerOn()`). If your 9604 has been set to a different baud rate, change `MODULE_BAUD`.
* The bus switches only pass a high level of about 2.3 - 2.5V, so the ESP32-S3 internal pull-up is enabled on RXD1 to take it to a full 3.3V.
* Before the RockBLOCK signals are connected (RB_ISO low), the supercapacitor charger is held off (RB_~CHG_EN high), so the 9604 does not start up until the Shield is ready.

## Turning the 9604 on

The 9604 does not always turn itself on when it is powered. For example, if it was powered down with `AT+CPWROFF` (`modulePowerOff()`, as in the library's `Satellite_Example5_Sleep`) and the RockBLOCK supercapacitors kept it powered, it stays off - silent, with its TX line high - until its PWR_ON pin is pulsed low. So, like `Satellite_Example5_Sleep`, this example calls `modulePowerOn()` and waits 5 seconds before it tries `begin()`.

`modulePowerOn()` holds PWR_ON low for 200 ms (`IRIDIUM_9604_POWER_ON_PULSE_PERIOD`; the 9604 needs 0.1 to 0.9 s), through the RB_PWR_ON_IN callback. Turning the 9604 off needs PWR_ON held low for 3.2 s (`powerOff()`), so the short pulse is not expected to turn off a 9604 which is already on. If the 9604 still does not respond after 10 attempts (for example because the supercapacitors were not charged at the first pulse), the example pulses PWR_ON again.

## Power and reset callbacks

The 9604 PWR_ON and RESET signals are driven through the TCA9555, not by ESP32-S3 GPIO pins, so the library is not given a power or reset pin. Instead, the example passes two callbacks to the library with `setPowerOnPinWriteCallback()` and `setResetPinWriteCallback()`. The library calls them with the level the 9604 pin should see: `false` = pull it low (asserted), `true` = release it.

| Library pin | TCA9555 pin | How the Shield drives it | Callback |
| :--- | :--- | :--- | :--- |
| PWR_ON | RB_PWR_ON_IN (P11) | High turns on a FET on the RockBLOCK, which pulls PWR_ON low | RB_PWR_ON_IN = not `state` |
| RESET_N | RB_RESET (P12) | High turns on FET Q5, which pulls the RockBLOCK manual reset (~MR) low | RB_RESET = not `state` |

The library uses them in `modulePowerOn()`, `powerOn()`, `powerOff()`, `hwEmergencyShutdown()` and `hwReset()`. This example calls `modulePowerOn()`.

## How it works

The 9604 is on `UART_NUM_1` ("Serial1"), installed with `uart_driver_install()` (4096 byte RX buffer) and `uart_set_pin()` on GPIO17 (TX) / GPIO18 (RX). The e-Paper update blocks the main loop for a while: the large buffer holds the 9604 data until the loop can read it. The library is started with `myModule.begin(UART_NUM_1, 115200)`.

The `esp_io_expander` component sets the TCA9555 output register to 0xFFFF when it is created, and `esp_io_expander_set_level()` only changes pins which are already outputs. Making RB_PWR_ON_IN or RB_RESET an output first would drive it high briefly, which would toggle the 9604 power or reset it. So the example writes the output register directly (the component's `write_output_reg`) to set the levels low while the pins are still inputs, then makes them outputs.

`myModule.bufferedPoll()` processes the `+UUGNMEA` URCs and calls the RMC callback. The callback copies the fields (`time`, `date`, `status`, `lat`, `NS`, `lon`, `EW`) with `getNmeaMessageFieldCallback()`. The library converts the NMEA `ddmm.mmmmm` latitude and `dddmm.mmmmm` longitude to degrees. The main loop then prints them and updates the display.

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper (10x20 font, four lines of 18 characters). Auto-update is turned off, so the four lines are sent to the display with a single partial `update()`.

Uses the [sparkfun/sparkfun_iridium_9604_library](https://components.espressif.com/components/sparkfun/sparkfun_iridium_9604_library), [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) components. To use a local copy of the Iridium 9604 library instead of the registry version, add an `override_path` to its entry in `main/idf_component.yml`.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
