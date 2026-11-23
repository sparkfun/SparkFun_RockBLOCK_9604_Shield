# Example05_NavSwitch

## What it tests

* **The five button Nav Switch (SW5):** LEFT, DOWN, CENTER, RIGHT and UP, on TCA9555 pins P00 to P04. Each button connects its pin to GND when pressed. There are no external pull-ups: the TCA9555 internal 100k pull-ups hold the pins high, so a pressed button reads **low**.
* **The TCA9555 interrupt output (GPIO_INT, GPIO39).** The TCA9555 pulls INT low when an input changes, and reading the Input Port registers clears it. INT is open-drain with no pull-up on the Shield, so the ESP32-S3 internal pull-up is used. The example waits for INT before reading the buttons, and also polls them once per second as a fallback. The console shows `INT` or `Poll` for each change, so you can see that the interrupt line works.
* **The e-Paper graphics:** `line()` and `circle()`, drawn with `COLOR_ON` and erased with `COLOR_OFF`, using partial updates.

## What it does

1. Drives **EXT_CS_1**, **EXT_CS_2** and **SD_CS** high to deselect the other devices on the shared SPI bus, and **VP_EN** high to power the e-Paper display.
2. Configures the TCA9555: **RGB_R**, **RGB_G**, **RGB_B** and **BUZZER** are outputs, driven low. All other pins, including the Nav Switch, are inputs.
3. Clears the e-Paper display with a **full** update. All later updates are **partial**.
4. When a button is pressed, draws its graphic. When it is released, erases the graphic by drawing it again with `COLOR_OFF`:
    * **CENTER:** a circle outline, radius 5 pixels, in the center of the display.
    * **LEFT, UP, RIGHT, DOWN:** an arrow outline pointing that way, arranged around the circle.
5. Places the display into deep sleep after each update. The next update wakes it automatically.

With all five buttons pressed, the display shows this (a 4x enlarged rendering of the pixels the example draws):

![All five Nav Switch buttons pressed](./NavSwitch_All_Pressed.png)

## How the graphics are drawn

The display is used in its rotated (landscape) orientation, 184 x 88 pixels. The circle is centered at (92, 44).

Each arrow is a single outline of seven `line()` segments: an equilateral triangle head (side 10 pixels) joined to a rectangular shaft (10 x 5 pixels). With whole pixels, the head is 10 pixels wide and 9 pixels tall. The outline is defined once, for an arrow pointing up, and rotated for each direction. The tail of each arrow is 5 pixels from the circle, so the tips are 29 pixels from the center.

Several buttons can be pressed at once: only the graphics that changed are drawn or erased, then one partial update shows them all. The console also prints which buttons are pressed and how long each partial update took.

Requires the [SparkFun SSD168x Library](https://github.com/sparkfun/SparkFun_SSD168x_Library) and the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later. The buttons are read with `io.read16()`, which reads both Input Port registers and so clears INT whichever port changed.
