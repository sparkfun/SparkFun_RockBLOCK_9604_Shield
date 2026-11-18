# Example01_Blink (ESP-IDF)

## What it does

1. Drives **EXT_CS_1** (GPIO1) and **EXT_CS_2** (GPIO2) high to deselect any devices on the JST SPI connector.
2. Drives **VP_EN** (GPIO4) low to disable the 3.3V_P peripheral power zone.
3. Starts the I2C bus (SDA GPIO8, SCL GPIO9) and checks that the TCA9555 port expander responds at address 0x20.
4. Sets **RGB_R** (P14), **RGB_G** (P15) and **RGB_B** (P13) to outputs and leaves all other expander pins as inputs.
5. Cycles the RGB LED through Off - Red - Green - Blue - Yellow - Magenta - Cyan - White, one second per color, forever. Each color name is printed to the console.

## How it works

The RGB LED (D1) is common-cathode, and each anode is driven directly by a TCA9555 pin through a resistor. Driving an expander pin high turns that color on. Yellow, Magenta, Cyan and White are made by turning on two or three colors together.

The TCA9555 and the LED are powered by the always-on 3.3V_A rail, so the LED works even though peripheral power is disabled.

Uses the [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) component on the ESP-IDF `i2c_master` bus. Creating the expander handle resets the TCA9555 to its defaults (all inputs, outputs all-high). The component only lets you set the level of a pin once it is an output, so there may be a sub-millisecond glitch at start-up while the pin is switched to an output and then driven low.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
