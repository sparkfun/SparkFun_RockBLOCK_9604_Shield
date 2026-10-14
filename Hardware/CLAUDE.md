# SparkFun RockBLOCK 9604 Shield

## Background

The SparkFun RockBLOCK 9604 Shield is a circuit board which mounts on top of another circuit board named the RockBLOCK 9604.

The folder which this file is located in contains the KiCad 10 design of the Shield (Schematic and PCB).

## RockBLOCK 9604

The RockBLOCK 9604 is an Iridium satellite and LTE-M communication board:

https://www.groundcontrol.com/product/rockblock-9604-satellite-cellular-iot-module/

## SparkFun RockBLOCK 9604 Shield

The SparkFun RockBLOCK 9604 Shield shares the same three mounting holes as the RockBLOCK 9604. The Shield is designed to mount on top the the RockBLOCK using three standoffs. The Shield connects to the RockBLOCK 2x13-way header using a 0.1" pitch pass-through header. The Shield can be connected to the RockBLOCK without soldering.

The SparkFun RockBLOCK 9604 Shield carries two micrcontrollers:

- STM32G030
    - The STM32G030 acts as a power supervisor
    - It will be programmed with simple code developed in STM32 Cube IDE
    - The code will be uploaded via the JTAG style "Debug" header
    - It controls the power to the other parts via: BUCK_EN which enables the main Buck regulator; and PWR_EN which enables a LM66200 power multiplexer and switch
    - From a cold start, the STM32G030 will enable BUCK_EN then PWR_EN to provide power to the other parts
    - If the MAX809 reset supervisor detects a low voltage, the STM32G030 will disable both BUCK_EN and PWR_EN, and then wait to be reset or for the voltage to recover. If the voltage recovers, the STM32G030 will re-enable power for the other parts
- ESP32-S3
    - The ESP32-S3 is the main microcontroller
    - It will be programmed with code developed in either the Arduino IDE or the Espressif IDF
    - The code will be uploaded via USB
    - The ESP32 provides WiFi and BLE communication
    - An I2C bus links the ESP32-S3 and the STM32G030. The ESP32-S3 can instruct the STM32G030 to place the combined system into sleep: for a pre-defined interval; or until woken by the IMU

## Power

The Shield is designed to have a low-power "sleep" current draw of under 100uA. This is acheived by the STM32G030 power supervisor turning off power to the ESP32-S3 and peripherals, and the STM32G030 being in a low-power sleep state.

The Shield can be powered from USB-C (5.0VDC) or a 2.1/5.5mm barrel jack (7.0VDC to 32.0VDC).

A low-dropout low-current high-input-voltage linear regulator provides power to the STM32G030 power supervisor. The regulator has very low quiescent current, to minimise power draw while the STM32G030 is in a low power sleep state.

The RockBLOCK 9604 is provided with 5V power via the LM66200 power multiplexer and switch. The LM66200 inputs are connected to: USB (USB-C) 5.0V power; and a AP63357DV Buck (switching) regulator. A switching regulator was used to provide the 0.5A needed by the RockBLOCK when the Shield is powered by the barrel jack. The Buck regulator is configured to output 5.16V, slightly higher than the 5.0V from USB. This is to prevent the LM66200 from oscillating rapidly between two near-identical 5.0V sources.

The Buck regulator has very low quescent current draw when it is disabled by the STM32G030 power supervisor (BUCK_EN low).

## Peripherals

### LSM6DSO IMU

This simple, low power IMU can be configured over I2C by the ESP32. It will be configured to provide a wake-on-motion interrupt. IMU_INT1 will be used to wake the STM32G030 from deep sleep.

The IMU is powered by the same linear regulator as the STM32G030 power supervisor.

### microSD

A microSD socket is provided, connected to the ESP32-S3 via SPI. The socket is powered by the peripheral regulator. Power can be enabled and disabled by the ESP32-S3.

### e-Paper display

A 18-way header and voltage generation circuitry for a small e-Paper display is included. The e-Paper display allows information to be displayed even while the Shield is powered down. The intent is that the Shield could: wake periodically, check for the arrival of a new Iridium SBD message, display that message on the e-Paper display, return to sleep. The message will remain visible while the Shield is in a low power sleep state.

The display will be the GDEM0097T61 0.97" e-Paper display by GoodDisplay:

https://www.good-display.com/product/486.html

### MS8607 Pressure, Humidity & Temperature Sensor

The MS8607 has been used on previous SparkFun products. It operates reliably at atmospheric pressures as low as 10mBar.

### Beeper

A beeper / buzzer is included to (e.g.) alert the user when a new Iridium SBD message arrives. The beeper is controlled by one GPIO pin of a TCA9555 I2C port expander.

### Navigation Switches

A 5-way navigation switch is included for user interaction. It is connected to the TCA9555 port expander.

### Peripheral Connections

Two SparkFun "Qwiic" I2C connectors are provided for external peripherals. Power comes from the switched peripheral regulator.

A 7-way JST connector allows the connection of external SPI peripherals. Power comes from the switched peripheral regulator. Two Chip Select signals are provided. The pinout mimics the pinout of PixHawk UAV Flight Controller.

A 4-way JST connector allows connection to the ESP32-S3 UART0 Tx and Rx pins for 3.3V UART communication. Power comes from the ESP32-S3 3.3V regulator.

A 6-way JST connector allows connection to: one ESP32-S3 ADC-capable GPIO pin; three TCA9555 port expander pins.

### RGB LED

A RGB LED is included to provide visual feedback. It is connected to the TCA9555 port expander. Note: this contains three discrete LED. It is not a one-wire LED with built-in controller. It is connected to the TCA9555 port expander. The LEDs can remain lit while the ESP32-S3 is in a sleep state (provided the peripheral power is left enabled).

## Other Notes

## Sleep Current

The two microcontroller design is to acieve the lowest possible sleep current. The STM32G030 can disable power to the ESP32-S3 and then place itself into a sleep state, to minimise current draw as much as possible.

### I2C Bus Isolation

The Shield includes two PCA9306 which can isolate: the ESP32 from the STM32G030; the peripherals connected externally to the "Qwiic" bus.

The I2C_ISO signal allows the STM32G030 to isolate the ESP32-S3 before turning off power to the ESP32-S3. This is to avoid the unpowered ESP32-S3 from pulling down the I2C bus and power leakage through the pull-up resistors.

The VP_EN signal is generated by the ESP32-S3 to enable the peripheral 3.3V regulator. When VP_EN is low, the peripheral regulator is disabled and the "Qwiic" peripheral I2C bus is isolated.

### UART Signal Isolation

Three 74CBTLV1G125 buffers are used to isoplate the three UART signals linking the RockBLOCK 9604 to the ESP32-S3. This is to prevent the Shield from pulling those signals down if: the Shield is unpowered; power is provided to the RockBLOCK 9604 directly through its USB connector during (e.g.) a 9604 firmware upgrade.

### RockBLOCK POWER ON

The RB_PWR_ON_IN signal from the TCA9555 port expander can be used to toggle the 9604 itself on and off. When RB_PWR_ON_IN is driven high, this causes an open-drain FET on the RockBLOCK to pull the 9604 power button connection low.

If the shield is unpowered, RB_PWR_ON_IN will be low, ensuring the FET is not enabled.

### RockBLOCK Manual Reset

The RockBLOCK 9604 includes a manual reset signal input. If the manual reset is driven low, this hard-resets the 9604. The RB_MR signal from the shield is from a FET open-drain output. The manual reset signal will only ever go low when the FET Gate is driven high by the RB_RESET signal from the TCA9555 port expander. If the Shield is unpowered, the FET Gate will be low and the FET Drain open-circuit.

## Work for Claude

### Task 1: Power Block Diagram

Create a nicely-formatted block diagram for the Shield power circuitry and strategy.

Write it to the project folder in PNG format.

Use clear blocks to show how: power is derived from USB or the barrel jack and is delivered to the RockBLOCK 9604; how the STM32G030 Power Supervisor is able to control the power by enabling the Buck regulator and LM66200 power multiplexer.

Show how the IMU shares the same power supply as the STM32G030 power supervisor.

Show how the ESP32-S3 controls the peripheral power to the: microSD, e-Paper display, external SPI peripherals, external Qwiic (I2C) peripherals, the buzzer / beeper.

### Task 2: Connectivity Diagram

Create a separate nicely-formatted diagram illustrating the purpose of the Shield connections: power (USB and barrel jack), RockBLOCK 2x13-way header, Qwiic connections, SPI JST connector, UART JST connector, spare ESP32-S3 GPIO pins IO47 and IO48, IO JST connector.

### Task 3: Evaluate the KiCad Design

Provide feedback on the Shield KiCad design, both schematic and PCB. Concentrate on: whether the design will achieve its objective of the lowest possible sleep current (with wake-on-timer or wake-on-motion); design aspects which require improvement; areas of the PCB design and routing which may require improvement.
