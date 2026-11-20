# Example03_e-Paper (ESP-IDF)

## What it does

1. Drives **EXT_CS_1** (GPIO1), **EXT_CS_2** (GPIO2), **SD_CS** (GPIO10) and the e-Paper **CS** (GPIO15) high, so every device on the shared SPI bus is deselected.
2. Drives **VP_EN** (GPIO4) high to enable the 3.3V_P peripheral power zone, which powers the e-Paper display.
3. Configures the TCA9555 port expander: **RGB_R**, **RGB_G**, **RGB_B** and **BUZZER** are outputs, driven low. All other expander pins are inputs.
4. Starts the e-Paper display, then displays four lines of "Lorem ipsum" placeholder text using the 10x20 font.
5. Places the e-Paper display into deep sleep. The text stays on the display with no power.

## How it works

The GoodDisplay GDEM0097T61 0.97" (184x88 pixels, SSD1680) e-Paper display is driven with the SparkFun SSD168x library in its rotated (landscape) orientation (`SSD1680SPI184x88Rotated`). With the 10x20 font it holds four lines of up to 18 characters.

The text utilities are in `EPaperText.h`, a small class that works on both Arduino and ESP-IDF:

| Method | What it does |
| :--- | :--- |
| `begin(...)` | Starts the display (same arguments as `SSD1680SPI184x88Rotated::begin()`) and selects the 10x20 font |
| `printf(...)` | Scrolls the bottom three lines up by one (erasing the top line), then prints to the bottom line. Text is truncated to 18 characters |
| `clearScreen()` | Quick erase of all four lines |
| `update()` | Draws the four lines and sends them to the display, waiting for the update to finish |
| `deepSleep()` | Waits for any update to finish, then places the display into deep sleep. The next update wakes it automatically |
| `setAutoUpdate(bool)` | `true` (default): `printf()` and `clearScreen()` update the display immediately. `false`: call `update()` yourself |
| `setPartialUpdates(bool)` | `false` (default): full updates. `true`: partial updates - faster, and no black-white flashing |

The text is held in a simple 2D char array, `lines[4][18 + 1]`. Each update erases the graphics buffer, redraws the four lines and sends them to the display. Every printed line is also echoed to the console.

This example turns off the automatic update, prints the four lines, then sends them with a single full update, so the display only refreshes once.

Uses the [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) component (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit). `sdkconfig.defaults` sets a 1000 Hz FreeRTOS tick and an 8 KB main task stack, as the SSD168x component recommends.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
