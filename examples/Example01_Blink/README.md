# Example01_Blink

## What it does

1. Drives **EXT_CS_1** (GPIO1) and **EXT_CS_2** (GPIO2) high to deselect any devices on the JST SPI connector.
2. Drives **VP_EN** (GPIO4) low to disable the 3.3V_P peripheral power zone.
3. Starts the I2C bus (SDA GPIO8, SCL GPIO9) and checks that the TCA9555 port expander responds at address 0x20.
4. Sets **RGB_R** (P14), **RGB_G** (P15) and **RGB_B** (P13) to outputs and leaves all other expander pins as inputs.
5. Cycles the RGB LED through Off - Red - Green - Blue - Yellow - Magenta - Cyan - White, one second per color, forever. Each color name is printed to the console.

## How it works

The RGB LED (D1) is common-cathode, and each anode is driven directly by a TCA9555 pin through a resistor. Driving an expander pin high turns that color on. Yellow, Magenta, Cyan and White are made by turning on two or three colors together.

The TCA9555 and the LED are powered by the always-on 3.3V_A rail, so the LED works even though peripheral power is disabled.

The TCA9555 Output Port registers power up as all-high. The sketch sets the RGB outputs low *before* making the pins outputs, so the LED does not flash white at start-up.

Uses the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later, with `SFE_PCA95XX io(PCA95XX_PCA9555)`. Expander pins 0-7 are P00-P07 and pins 8-15 are P10-P17.
