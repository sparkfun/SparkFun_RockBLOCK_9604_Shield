# Example07_IO (ESP-IDF)

## What it tests

The IO connections:

| Signal | Connects to | 6-way JST IO connector (J2) | Pull-up |
| :--- | :--- | :---: | :--- |
| 3.3V | 3.3V_A (always on) | pin 1 | - |
| IO14 (ADC) | ESP32-S3 GPIO14 | pin 2 | ESP32-S3 internal pull-up |
| IO6 | TCA9555 P06 | pin 3 | TCA9555 internal 100k pull-up |
| IO7 | TCA9555 P07 | pin 4 | TCA9555 internal 100k pull-up |
| IO17 | TCA9555 P17 | pin 5 | TCA9555 internal 100k pull-up |
| GND | GND | pin 6 | - |
| IO47 | ESP32-S3 GPIO47 | GPIO header | ESP32-S3 internal pull-up |
| IO48 | ESP32-S3 GPIO48 | GPIO header | ESP32-S3 internal pull-up |

GPIO14, GPIO47 and GPIO48 have no pull-ups on the Shield, so the example enables the ESP32-S3 internal pull-ups. Every pin therefore reads **H** when nothing is connected, and **L** when it is connected to GND. To test: connect each pin to GND (pin 6 of the JST connector) in turn, and check that it changes from H to L. IO14 is the ADC pin; here it is read as a digital input.

## What it does

1. Deselects every device on the shared SPI bus, enables peripheral power (VP_EN) for the e-Paper display, and configures the TCA9555: RGB_R, RGB_G, RGB_B and BUZZER are outputs, driven low; all other pins, including IO6, IO7 and IO17, are inputs.
2. Clears the e-Paper display with a **full** update.
3. Once per second, reads the six pins and prints their state (H = digital high, L = digital low) to the console, and to the e-Paper display with a **partial** update:

```
IO14 : H  IO47 : H
IO6  : L  IO48 : L
IO7  : H
IO17 : L
```

4. Places the display into deep sleep after each update. The next update wakes it automatically.

The display uses the four-line text buffer from Example03 and Example04 (`EPaperText.h`), with the 10x20 font: four lines of up to 18 characters. Each second, the four lines are printed with `ePaper.printf()`, which scrolls them up into place and echoes them to the console. Automatic updates are turned off, so all four lines are then sent to the display with a single `ePaper.update()`. This is how the display looks (a 4x enlarged rendering of the pixels the library draws):

![Example07_IO display](./Example07_IO_Display.png)

Uses the [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) component (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit). IO6, IO7 and IO17 are read with `esp_io_expander_get_level()`.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
