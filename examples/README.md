# SparkFun RockBLOCK 9604 Shield - Arduino Examples

These examples test the hardware of the SparkFun RockBLOCK 9604 Shield. They run on the ESP32-S3 on the Shield.
The STM32G030 Power Supervisor should have the firmware from [Firmware/STM32G030_Power_Supervisor](../Firmware/STM32G030_Power_Supervisor) uploaded onto it.

## Requirements

* Arduino IDE with the [espressif/arduino-esp32](https://github.com/espressif/arduino-esp32) board package (v3.x)
* Board settings:
    * Board: **ESP32S3 Dev Module**
    * USB CDC On Boot: **Enabled** - `Serial` is the native USB port on the USB-C connector
    * Flash Size: **16MB**, PSRAM: **OPI PSRAM** (ESP32-S3-WROOM-1U-N16R8)
* Libraries:
    * [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) **v1.0.3 or later** - adds 16-bit PCA9555 / TCA9555 support
    * [SparkFun u-blox GNSS v4 Library](https://github.com/sparkfun/SparkFun_u-blox_GNSS_v4) - u-blox GNSS (Example08, Example09, Example10 and Example23)
    * [SparkFun SSD168x Library](https://github.com/sparkfun/SparkFun_SSD168x_Library) - e-Paper display (Example03 onwards)
    * [SparkFun Qwiic 6DoF LSM6DSO Arduino Library](https://github.com/sparkfun/SparkFun_Qwiic_6DoF_LSM6DSO_Arduino_Library) - LSM6DSOX IMU register access (Example12, Example14 and Example15)
    * [SparkFun Iridium 9604 Library](https://github.com/sparkfun/SparkFun_Iridium_9604_Library) - RockBLOCK 9604 communication (Example20 onwards)
    * [ESPAsyncWebServer](https://github.com/ESP32Async/ESPAsyncWebServer) and [AsyncTCP](https://github.com/ESP32Async/AsyncTCP) by ESP32Async - the Example21 web server and WebSocket

## Examples

| Example | Summary |
| :--- | :--- |
| [Example01_Blink](./Example01_Blink) | Disables peripheral power and cycles the RGB LED through Off-Red-Green-Blue-Yellow-Magenta-Cyan-White via the TCA9555 port expander, one second per color |
| [Example02_Beep](./Example02_Beep) | Enables peripheral power and bit-bangs the passive buzzer via the TCA9555 port expander to play a Doh-Ray-Me tune every 5 seconds, printing the I2C write timing and achieved note frequencies |
| [Example03_e-Paper](./Example03_e-Paper) | Displays four lines of "Lorem ipsum" text on the e-Paper display with the 10x20 font, then puts the display into deep sleep. Includes `EPaperText.h`: a four-line text terminal with `printf`, scrolling and `clearScreen` |
| [Example04_microSD](./Example04_microSD) | Checks SD_DET, then lists the microSD root folder file names and the used / free space on the e-Paper display, 1 line per second, using partial updates and deep sleep between lines |
| [Example05_NavSwitch](./Example05_NavSwitch) | Reads the five button Nav Switch through the TCA9555 (and its INT output) and draws an arrow or circle outline on the e-Paper display for each pressed button, erasing it on release, using partial updates |
| [Example06_Serial1Loopback](./Example06_Serial1Loopback) | Echoes everything between the USB port and Serial1 (TXD0 / RXD0 on the 4-way JST connector). With RX connected to TX, anything you type is echoed back: a loopback test of the connector |
| [Example07_IO](./Example07_IO) | Once per second, reads the IO connections (6-way JST: IO14 / ADC, IO6, IO7, IO17) and the GPIO header (IO47, IO48), and prints H / L to the console and the e-Paper display (partial updates) |
| [Example08_QwiicGNSS](./Example08_QwiicGNSS) | Tests the Qwiic I2C bus and connectors with a u-blox GNSS: prints the NAV-PVT time, date, latitude, longitude and altitude to the console and the e-Paper display (partial updates) |
| [Example09_SerialGNSS](./Example09_SerialGNSS) | Tests UART0 / Serial1 (4-way JST connector J12) with a u-blox GNSS: prints the NAV-PVT time, date, latitude, longitude and altitude to the console and the e-Paper display (partial updates) |
| [Example10_SPIGNSS](./Example10_SPIGNSS) | Tests the SPI bus and the 7-way JST SPI connector (J13) with a u-blox GNSS (chip select EXT_CS_1 or EXT_CS_2): prints the NAV-PVT time, date, latitude, longitude and altitude to the console and the e-Paper display (partial updates) |
| [Example11_PHT](./Example11_PHT) | Once per second, reads the pressure, humidity and temperature from the MS8607 PHT sensor, and prints them to the console and the e-Paper display (partial updates) |
| [Example12_PowerSupervisor_Sleep](./Example12_PowerSupervisor_Sleep) | Reads the STM32G030 power supervisor firmware version, disables wake-on-motion and wake-on-sound, puts the LSM6DSOX IMU into its lowest power state, sets the supervisor sleep duration to 10 seconds, reads the MIC ADC once per second for 10 seconds, then tells the supervisor to sleep: the ESP32-S3 is powered off for 10 seconds |
| [Example13_PowerSupervisor_Update](./Example13_PowerSupervisor_Update) | Reads the STM32G030 power supervisor firmware version, then (after confirmation on the console) updates the supervisor firmware over I2C using the STM32 bootloader (AN2606 / AN4221) |
| [Example14_PowerSupervisor_WakeOnSound](./Example14_PowerSupervisor_WakeOnSound) | Puts the LSM6DSOX IMU into its lowest power state, then samples the MIC through the STM32G030 power supervisor at 10Hz, printing the level plus the 10-second average and peak. On a key press, sets the MIC threshold from them, enables wake-on-sound, sets a 60 second sleep and tells the supervisor to sleep: a noise wakes the Shield |
| [Example15_PowerSupervisor_WakeOnMotion](./Example15_PowerSupervisor_WakeOnMotion) | Configures the LSM6DSOX IMU wake-up (motion) interrupt on INT1, enables supervisor wake-on-motion, sets a 60 second sleep and tells the supervisor to sleep: moving the Shield wakes it |
| [Example20_9604_NMEA_RMC](./Example20_9604_NMEA_RMC) | With the Shield mounted on the RockBLOCK 9604: connects the RockBLOCK signals (RB_ISO), enables the supercapacitor charger, gives the library PWR_ON / RESET callbacks (via the TCA9555), waits 10 seconds, pulses PWR_ON to turn the 9604 on, and retries begin() until the 9604 responds. Then enables the 9604 GNSS NMEA RMC message and prints the time, date, latitude and longitude to the console and the e-Paper display (partial updates) |
| [Example21_9604_Satellite_SBD_WiFi_Gateway](./Example21_9604_Satellite_SBD_WiFi_Gateway) | With the Shield mounted on the RockBLOCK 9604: creates a WPA2 / WPA3 WiFi Access Point (SSID from the 9604 serial number, random password shown on the e-Paper) with a captive portal web page. Send and receive Iridium SBD messages from the page, which also shows the GNSS time, date and position. One page has the 'write' privileges; the others are read only. Uses Iridium credits! |
| [Example22_9604_Ping](./Example22_9604_Ping) | With the Shield mounted on the RockBLOCK 9604: starts the 9604 as in Example20, waits for it to register on the LTE-M network and checks the PDP context. Then pings the server you enter on the console, and prints each result (host, IP address, round trip time, TTL) to the console and the e-Paper display (partial updates). Needs a SIM with a data plan |
| [Example23_9604_GNSS_NTRIP_Caster](./Example23_9604_GNSS_NTRIP_Caster) | With the Shield mounted on the RockBLOCK 9604 and an RTK u-blox GNSS (e.g. ZED-F9P) on Qwiic: starts the 9604 as in Example20, connects to an NTRIP Caster over LTE-M and pushes the RTCM corrections to the GNSS. Prints the NAV-PVT latitude, longitude, height (hMSL), fix type, RTK carrier solution and horizontal accuracy to the console and the e-Paper display (partial updates). Needs a SIM with a data plan |

## Shield Pin Map (used by the examples)

### ESP32-S3 GPIO

| Signal | ESP32-S3 GPIO | Notes |
| :--- | :---: | :--- |
| EXT_CS_1 | 1 | JST SPI connector chip select 1 - active low |
| EXT_CS_2 | 2 | JST SPI connector chip select 2 - active low |
| VP_EN | 4 | High enables the 3.3V_P peripheral power zone (10k pull-down) |
| EP_BUSY | 5 | e-Paper BUSY |
| EP_RES | 6 | e-Paper RES# (reset) |
| EP_DC | 7 | e-Paper D/C# (data / command) |
| SDA | 8 | Main I2C bus data |
| SCL | 9 | Main I2C bus clock |
| SD_CS | 10 | microSD chip select - active low |
| SPI_PICO | 11 | Shared SPI bus PICO (MOSI) |
| SPI_SCLK | 12 | Shared SPI bus SCLK |
| SPI_POCI | 13 | Shared SPI bus POCI (MISO) - used by the microSD card |
| IO14 | 14 | ADC - 6-way JST IO connector (J2) pin 2 |
| EP_CS | 15 | e-Paper CS# (chip select) |
| GPIO_INT | 39 | TCA9555 interrupt - active low |
| SD_DET | 42 | microSD card detect - high when a card is inserted (10k pull-down) |
| TXD0 | 43 | Serial1 TX - 4-way JST connector (J12) pin 2 |
| RXD0 | 44 | Serial1 RX - 4-way JST connector (J12) pin 3 |
| IO47 | 47 | GPIO header |
| IO48 | 48 | GPIO header |

### TCA9555 Port Expander (I2C address 0x20)

| Pin number | Port pin | Signal |
| :---: | :---: | :--- |
| 0 | P00 | LEFT |
| 1 | P01 | DOWN |
| 2 | P02 | CENTER |
| 3 | P03 | RIGHT |
| 4 | P04 | UP |
| 5 | P05 | RB_PWR |
| 6 | P06 | IO6 |
| 7 | P07 | IO7 |
| 8 | P10 | BUZZER |
| 9 | P11 | RB_PWR_ON_IN |
| 10 | P12 | RB_RESET |
| 11 | P13 | RGB_B |
| 12 | P14 | RGB_R |
| 13 | P15 | RGB_G |
| 14 | P16 | RB_ISO |
| 15 | P17 | IO17 |

The TCA9555, the RGB LED and the main I2C bus devices are powered by the always-on 3.3V_A rail.
The buzzer is a passive (magnetic) buzzer powered by the 3.3V_P peripheral rail (VP_EN). It must be driven with a square wave at the note frequency.
The e-Paper display and the microSD card are also powered by the 3.3V_P peripheral rail, and share the SPI bus.
