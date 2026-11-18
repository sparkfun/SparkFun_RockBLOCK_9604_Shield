# SparkFun RockBLOCK 9604 Shield - ESP-IDF Examples

These examples test the hardware of the SparkFun RockBLOCK 9604 Shield. They run on the ESP32-S3 on the Shield.
The STM32G030 Power Supervisor should have the firmware from [Firmware/STM32G030_Power_Supervisor](../Firmware/STM32G030_Power_Supervisor) uploaded onto it.

## Requirements

* [ESP-IDF](https://docs.espressif.com/projects/esp-idf/en/latest/esp32s3/get-started/) v5.2 or later (the examples use the `i2c_master` driver)
* Components are fetched automatically by the IDF Component Manager from each example's `main/idf_component.yml`:
    * [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) - TCA9555 port expander

## Building

Each example is a standalone IDF project. `sdkconfig.defaults` selects the ESP32-S3 target, 16MB flash, and the native USB (USB Serial/JTAG) console.

```
cd Example01_Blink
idf.py set-target esp32s3
idf.py build flash monitor
```

## Examples

| Example | Summary |
| :--- | :--- |
| [Example01_Blink](./Example01_Blink) | Disables peripheral power and cycles the RGB LED through Off-Red-Green-Blue-Yellow-Magenta-Cyan-White via the TCA9555 port expander, one second per color |
| [Example02_Beep](./Example02_Beep) | Enables peripheral power and bit-bangs the passive buzzer via the TCA9555 port expander to play a Doh-Ray-Me tune every 5 seconds, printing the I2C write timing and achieved note frequencies |

## Shield Pin Map (used by the examples)

### ESP32-S3 GPIO

| Signal | ESP32-S3 GPIO | Notes |
| :--- | :---: | :--- |
| EXT_CS_1 | 1 | JST SPI connector chip select 1 - active low |
| EXT_CS_2 | 2 | JST SPI connector chip select 2 - active low |
| VP_EN | 4 | High enables the 3.3V_P peripheral power zone (10k pull-down) |
| SDA | 8 | Main I2C bus data |
| SCL | 9 | Main I2C bus clock |
| GPIO_INT | 39 | TCA9555 interrupt - active low |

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
