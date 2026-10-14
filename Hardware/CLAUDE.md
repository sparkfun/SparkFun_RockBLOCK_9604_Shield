# SparkFun RockBLOCK 9604 Shield

## Background

The SparkFun RockBLOCK 9604 Shield is a circuit board which mounts on top of another circuit board named the RockBLOCK 9604.

The folder which this file is located in contains the KiCad 10 design of the Shield (Schematic and PCB):

- `SparkFun_RockBLOCK_9604_Shield.kicad_sch` - root schematic sheet (power, MCUs, sensors, storage, display, connectors)
- `IO.kicad_sch` - hierarchical sheet "IO" (TCA9555 I/O expander, RockBLOCK signal isolation, RockBLOCK power / reset control, RGB LED, buzzer, switches, IO connector)
- `SparkFun_RockBLOCK_9604_Shield.kicad_pcb` - 4-layer PCB, 72.0 mm × 72.5 mm, revision v01
- `SparkFun_RockBLOCK_9604_Shield_Power_Block_Diagram.png` - power architecture diagram
- `SparkFun_RockBLOCK_9604_Shield_Connectivity_Diagram.png` - connector / connectivity diagram
- `Design_Review.md` - design review of the schematic and PCB

The RockBLOCK 9604 data sheet (preliminary) is in `../docs/RockBLOCK-9604-Data-Sheet.pdf`.

## RockBLOCK 9604

The RockBLOCK 9604 is a combined Iridium satellite (Short Burst Data), LTE-M (Cat-M1) cellular and GNSS communication board, built around the Iridium 9604 transceiver:

https://www.groundcontrol.com/product/rockblock-9604-satellite-cellular-iot-module/

Key points from the data sheet which affect the Shield design:

- Power input: 5 V (USB-C or the 26-way header), or a 3.7 V Li-ion battery on VBAT_IN. Inrush / input current is limited to 470 mA; transmit peaks (1.4 W) are supplied by on-board supercapacitors.
- Sleep power is below 0.5 mW; idle is approximately 200 mW.
- Host UART: 3.3 V LVTTL, 5 V tolerant. The On/Off input is also 3.3 V LVTTL, 5 V tolerant.
- The 26-way 0.1" header carries power, the UART, Network Available, Ring Indicator, the On/Off input, GPIO, an ADC input and an I²C port.

## SparkFun RockBLOCK 9604 Shield

The SparkFun RockBLOCK 9604 Shield shares the same three mounting holes as the RockBLOCK 9604. The Shield is designed to mount on top of the RockBLOCK using three standoffs. The Shield connects to the RockBLOCK 2x13-way header using a 0.1" pitch SMD pass-through header (J4). The Shield can be connected to the RockBLOCK without soldering.

The SparkFun RockBLOCK 9604 Shield carries two microcontrollers:

- STM32G030F6P6 (U5, TSSOP-20)
    - The STM32G030 acts as a power supervisor
    - It will be programmed with simple code developed in STM32CubeIDE
    - The code will be uploaded via SWD using the 2x5-way 1.27 mm Cortex "Debug" header (J6)
    - It controls the power to the other parts via: BUCK_EN (PA0) which enables the main AP63357 Buck regulator; and PWR_~EN (PA1) which drives the active-low ~ON input of the LM66200 power multiplexer and switch (PWR_~EN low = 5V output on)
    - From a cold start, the STM32G030 will enable BUCK_EN, then pull PWR_~EN low, to provide power to the other parts
    - The MAX809T reset supervisor (U3) monitors the STM32G030's own 3.3V rail and drives ~LOW (PA3) low when that rail falls below approximately 3.08 V. When ~LOW is asserted, the STM32G030 will disable BUCK_EN, drive PWR_~EN high, and then wait to be reset or for the voltage to recover. If the voltage recovers, the STM32G030 will re-enable power for the other parts. (Note: because the monitored rail is the regulated 3.3V supervisor rail, this only trips when the input supply has fallen to roughly 4 V. See `Design_Review.md`.)
    - I2C_ISO (PA2) enables the PCA9306 (U7) which connects the supervisor I²C bus to the ESP32-S3 I²C bus
    - IMU_INT1 (PA4) from the LSM6DSOX is used for wake-on-motion
    - PA5 drives the yellow "SUP" status LED (D6) via R3 (2.2k)
    - PB6 / PB7 are SCL_ISO / SDA_ISO (supervisor I²C bus, shared with the IMU)
    - The WAKE button (SW3) is connected to NRST: pressing it resets the STM32G030, causing a cold start (power-up)
    - Unused: PA6, PA7, PB0, PA11, PA12 and the OSC_IN / OSC_OUT pins (no crystal is fitted; the RTC must run from the internal LSI oscillator)
- ESP32-S3 (U13, ESP32-S3-WROOM-1U-N16R8: 16 MB flash, 8 MB PSRAM)
    - The ESP32-S3 is the main microcontroller
    - It will be programmed with code developed in either the Arduino IDE or the Espressif IDF
    - The code will be uploaded via USB (native USB on IO19 / IO20, USB-C connector J3). RESET (SW1, on EN) and BOOT (SW2, on IO0) buttons are provided
    - The ESP32 provides WiFi and BLE communication. The -1U module has a U.FL antenna connector: a short U.FL pigtail links the module to J9 (U.FL) on the Shield, which connects via a 50 Ω coplanar trace to the edge-mount SMA connector J8
    - An I²C bus links the ESP32-S3 and the STM32G030 (via the PCA9306 U7). The ESP32-S3 can instruct the STM32G030 to place the combined system into sleep: for a pre-defined interval; or until woken by the IMU

### ESP32-S3 pin allocation

| GPIO | Signal | Function |
|---|---|---|
| EN | ~RESET | RESET button SW1, 10k pull-up R21, 0.1 µF C28 |
| IO0 | ~BOOT | BOOT button SW2 |
| IO1 / IO2 | EXT_~CS_1 / EXT_~CS_2 | External SPI chip selects (J13 pins 5 / 6) |
| IO4 | VP_EN | Peripheral 3.3V_P regulator enable + Qwiic I²C isolator enable (10k pull-down R26) |
| IO5 / IO6 / IO7 / IO15 | eP_BUSY / eP_~RES / eP_D/~C / eP_~CS | e-Paper display control |
| IO8 / IO9 | SDA / SCL | Main I²C bus |
| IO10 | SD_~CS | microSD chip select (10k pull-up) |
| IO11 / IO12 / IO13 | PICO / SCLK / POCI | Shared SPI bus: microSD, e-Paper, external SPI (J13) |
| IO14 | ADC | IO connector J2 pin 2 (note: ADC2 channel) |
| IO16 | RXD2 | RockBLOCK TXDO_GNSS (via 74CBTLV1G125 U9) |
| IO17 | TXD1 | RockBLOCK TXDI (via 74CBTLV1G125 U2) |
| IO18 | RXD1 | RockBLOCK RXDO (via 74CBTLV1G125 U16) |
| IO19 / IO20 | USB D− / D+ | USB-C J3 (DT1042-04SO ESD protection D3) |
| IO21 | RB_~CHG_EN | RockBLOCK ~CHG_EN (J4 pin 22) and the ~OE of all three 74CBTLV1G125 buffers |
| IO38 | IMU_INT2 | LSM6DSOX INT2 |
| IO39 | GPIO_~INT | TCA9555 interrupt (open drain, no external pull-up) |
| IO40 | RB_NET_AVAIL | RockBLOCK Network Available (J4 pin 11, direct) |
| IO41 | RB_RI | RockBLOCK Ring Indicator (J4 pin 6, direct) |
| IO42 | SD_DET | microSD card detect (10k pull-down) |
| IO43 / IO44 | TXD0 / RXD0 | UART0, JST connector J12 |
| IO47 / IO48 | IO47 / IO48 | Spare, 0.1" header J14 |
| IO3, IO45, IO46 | - | Not connected (strapping pins) |
| IO35 / IO36 / IO37 | - | Not connected (used by the octal PSRAM) |

### TCA9555 I/O expander (U17, I²C address 0x20)

The TCA9555 is powered from 3.3V_A (MAIN zone). Its interrupt output (GPIO_~INT) goes to ESP32-S3 IO39. Input pins have internal 100k pull-ups.

| Pin | Signal | Function |
|---|---|---|
| P00 - P04 | LEFT / DOWN / CENTER / RIGHT / UP | 5-way navigation switch SW5 (switches to GND) |
| P05 | RB_PWR | "PWR" push button SW4 (to GND) |
| P06 | - | Not connected |
| P07 | IO7 | IO connector J2 pin 3 |
| P10 | BUZZER | Buzzer driver FET Q2 gate (100 Ω series, 10k pull-down) |
| P11 | RB_PWR_ON_IN | RockBLOCK On/Off input (J4 pin 16, 10k pull-down R37) |
| P12 | RB_RESET | RockBLOCK manual reset FET Q5 gate (100 Ω series, 10k pull-down) |
| P13 / P14 / P15 | RGB_B / RGB_R / RGB_G | RGB LED D1 anodes (1k / 4.7k / 1k series resistors) |
| P16 / P17 | IO16 / IO17 | IO connector J2 pins 4 / 5 |

## Power

The Shield is designed to have a low-power "sleep" current draw of under 100 µA. This is achieved by the STM32G030 power supervisor turning off power to the ESP32-S3, the RockBLOCK and peripherals, and the STM32G030 being in a low-power sleep state.

The Shield can be powered from USB-C (5.0 VDC) or a 2.1/5.5 mm barrel jack (J5). The schematic labels the barrel jack input as 7 V - 30 V; this document previously stated 7.0 VDC to 32.0 VDC. The AP63357 is rated to 32 V, so 7 V - 30 V should be treated as the supported input range. There is no reverse-polarity or transient protection on the barrel jack input.

The design is divided into three power zones (labelled in the schematic):

- SUPERVISOR (3.3V net): always powered when any input is present. STM32G030, MAX809T, LSM6DSOX IMU, PCA9306 U7 (supervisor side), Debug header, SUP LED
- MAIN (5V and 3.3V_A nets): switched by the STM32G030 via BUCK_EN and PWR_~EN. RockBLOCK 9604, ESP32-S3, TCA9555, MS8607, PCA9306 U15 (ESP32 side), UART buffer U2, IO connectors J2 / J12 / J14, PWR LED
- PERIPHERAL (3.3V_P net): switched by the ESP32-S3 via VP_EN. microSD, e-Paper, external SPI (J13), Qwiic (J7 / J11), buzzer, PER LED

A low-dropout low-current high-input-voltage linear regulator (RT9058-33, U4: 36 V max input, 100 mA, 2 µA quiescent current) provides power to the STM32G030 power supervisor. It is fed from both VIN (barrel jack) and VUSB through a diode-OR (BAS16J D4 / D5), so the supervisor runs from either source. Solder jumper JP3 "MEAS" (normally closed) is in series with the regulator input, allowing the supervisor-zone current to be measured. The regulator has very low quiescent current, to minimise power draw while the STM32G030 is in a low power sleep state.

The RockBLOCK 9604 is provided with 5V power (J4 pin 2) via the LM66200 power multiplexer and switch (U11). The LM66200 inputs are connected to: USB (USB-C) 5.0V power (VIN1); and an AP63357DV Buck (switching) regulator (VIN2). The LM66200 automatically selects the higher of the two inputs. A switching regulator was used to provide the 0.5A needed by the RockBLOCK when the Shield is powered by the barrel jack. The Buck regulator is configured to output 5.16V (R1 = 180k, R2 = 33k, VREF = 0.8 V, 6.8 µH inductor L3), slightly higher than the 5.0V from USB. This is to prevent the LM66200 from oscillating rapidly between two near-identical 5.0V sources. With 1% resistors the buck output will be in the range 5.08 V - 5.25 V.

The Buck regulator has very low quiescent current draw when it is disabled by the STM32G030 power supervisor (BUCK_EN low): 3 µA maximum shutdown current. The AP63357 Power Good output is not used.

The switched 5V output of the LM66200 also feeds two RT9080-3.3 LDOs (600 mA, 5.5 V max input):

- U10 generates 3.3V_A for the ESP32-S3 and other MAIN-zone parts. Its EN pin is tied to 5V, so it is on whenever the LM66200 output is on.
- U12 generates 3.3V_P for the PERIPHERAL zone. Its EN pin is driven by VP_EN from ESP32-S3 IO4 (10k pull-down, so the peripheral rail defaults to off).

Indicator LEDs: PWR (red D9, on 3.3V_A, disable by opening JP1); PER (blue D8, on 3.3V_P, disable by opening JP2); SUP (yellow D6, driven by STM32 PA5).

Test points are provided for each rail: TP11 VUSB, TP20 BUCK (5.16V), TP21 SUP (3.3V), TP18 MAIN (3.3V_A), TP19 PER (3.3V_P).

## Peripherals

### LSM6DSOX IMU

This simple, low power IMU (U8, I²C address 0x6B) can be configured over I²C by the ESP32 (via the PCA9306 U7) or by the STM32G030 directly. It will be configured to provide a wake-on-motion interrupt. IMU_INT1 will be used to wake the STM32G030 from deep sleep. IMU_INT2 is connected to ESP32-S3 IO38.

The IMU is powered by the same linear regulator as the STM32G030 power supervisor, and shares the supervisor I²C bus (SCL_ISO / SDA_ISO, 2.2k pull-ups R11 / R12). The schematic notes a typical current of 26 µA in low-power mode at 52 Hz.

### microSD

A microSD socket (J10, friction fit) is provided, connected to the ESP32-S3 via SPI. The socket is powered by the peripheral regulator (3.3V_P). Power can be enabled and disabled by the ESP32-S3 (VP_EN), but note that this rail is shared with the e-Paper display, external SPI and Qwiic connectors and the buzzer. SD_~CS, PICO and POCI have 10k pull-ups to 3.3V_P. Card detect (SD_DET, IO42) has a 10k pull-down. DAT1 and DAT2 are not connected. A DF5A5.6LFU ESD array (D10) protects the SPI lines.

### e-Paper display

An 18-way 0.5 mm pitch FPC connector (J1, bottom contact, hinged) and voltage generation circuitry (boost converter L1 / Q1 / D2 / D7 / D11 generating VGH and VGL) for a small e-Paper display is included. The display uses the shared SPI bus plus eP_~CS (IO15), eP_D/~C (IO7), eP_~RES (IO6) and eP_BUSY (IO5), and is powered from 3.3V_P. The e-Paper display allows information to be displayed even while the Shield is powered down. The intent is that the Shield could: wake periodically, check for the arrival of a new Iridium SBD message, display that message on the e-Paper display, return to sleep. The message will remain visible while the Shield is in a low power sleep state.

The display will be the GDEM0097T61 0.97" e-Paper display by GoodDisplay:

https://www.good-display.com/product/486.html

### MS8607 Pressure, Humidity & Temperature Sensor

The MS8607 (U1) has been used on previous SparkFun products. It operates reliably at atmospheric pressures as low as 10 mbar (range 10 - 2000 mbar, 0 - 100 %RH, -40 to +85 °C). It is powered from 3.3V_A (MAIN zone) and is on the main I²C bus at addresses 0x76 (pressure and temperature) and 0x40 (humidity).

### Beeper

A beeper / buzzer (BZ1, 9 mm SMD) is included to (e.g.) alert the user when a new Iridium SBD message arrives. The buzzer is powered from 3.3V_P and switched by an AO3404A N-FET (Q2) with a flyback diode (D12). The FET is controlled by one GPIO pin (P10) of the TCA9555 I²C port expander. Solder jumper JP7 "VOL" (normally closed) can be opened and a 100 - 1000 Ω resistor fitted to reduce the volume.

### Navigation Switches

A 5-way navigation switch (SW5) is included for user interaction. It is connected to the TCA9555 port expander (P00 - P04). A separate "PWR" push button (SW4) is connected to TCA9555 P05.

### Peripheral Connections

Two SparkFun "Qwiic" I²C connectors (J7, J11, JST-SH 1.0 mm 4-way) are provided for external peripherals. Power comes from the switched peripheral regulator (3.3V_P). The Qwiic bus (SCL_QWIIC / SDA_QWIIC) is connected to the main I²C bus via a PCA9306 (U15), enabled by VP_EN. It has its own 2.2k pull-ups (R13 / R14) which can be removed by cutting JP6 "I2C_PER".

A 7-way JST-GH (1.25 mm, locking) connector (J13) allows the connection of external SPI peripherals. Power comes from the switched peripheral regulator (3.3V_P) by default; jumper JP9 "VS" can be changed to select 5V instead. Two Chip Select signals are provided (IO1, IO2). The pinout mimics the pinout of the Pixhawk UAV Flight Controller: 1 VCC, 2 SCLK, 3 POCI (MISO), 4 PICO (MOSI), 5 ~CS1, 6 ~CS2, 7 GND.

A 4-way JST-GH connector (J12) allows connection to the ESP32-S3 UART0 Tx (IO43) and Rx (IO44) pins for 3.3V UART communication: 1 VCC, 2 TXD0, 3 RXD0, 4 GND. Power comes from the ESP32-S3 3.3V regulator (3.3V_A) by default; jumper JP8 "VU" can be changed to select 5V instead.

A 6-way JST-GH connector (J2) allows connection to: one ESP32-S3 ADC-capable GPIO pin (IO14); three TCA9555 port expander pins (P07, P16, P17). Pinout: 1 3.3V_A, 2 ADC, 3 IO7, 4 IO16, 5 IO17, 6 GND.

A 4-way 0.1" header (J14) provides the spare ESP32-S3 GPIO pins IO47 and IO48: 1 3.3V_A, 2 IO47, 3 IO48, 4 GND.

DF5A5.6LFU ESD arrays protect the signals on J2 (D13), J12 (D15) and J13 (D14).

### RGB LED

A 5050 RGB LED (D1) is included to provide visual feedback. Note: this contains three discrete LEDs (common cathode). It is not a one-wire LED with built-in controller. The anodes are driven by the TCA9555 port expander (P13 blue, P14 red, P15 green) via current-limiting resistors. Because the TCA9555 is powered from 3.3V_A, the LEDs can remain lit while the ESP32-S3 is in its own deep-sleep state (provided the STM32G030 keeps the MAIN zone powered). They will go out when the STM32G030 removes power for a system sleep.

## Other Notes

### Sleep Current

The two-microcontroller design is to achieve the lowest possible sleep current. The STM32G030 can disable power to the ESP32-S3, the RockBLOCK and all peripherals, and then place itself into a sleep state, to minimise current draw as much as possible. In system sleep only the SUPERVISOR zone (RT9058, MAX809T, STM32G030, LSM6DSOX) plus the shutdown currents of the AP63357 and LM66200 should draw current.

### I²C Buses

There are three I²C bus segments:

- Supervisor bus (SCL_ISO / SDA_ISO, 3.3V supervisor rail, 2.2k pull-ups R11 / R12): STM32G030, LSM6DSOX
- Main bus (SCL / SDA, 3.3V_A, 2.2k pull-ups R9 / R10, removable via JP5 "I2C"): ESP32-S3, TCA9555, MS8607
- Qwiic bus (SCL_QWIIC / SDA_QWIIC, 3.3V_P, 2.2k pull-ups R13 / R14, removable via JP6 "I2C_PER"): J7, J11

### I²C Bus Isolation

The Shield includes two PCA9306 which can isolate: the ESP32 from the STM32G030 (U7); the peripherals connected externally to the "Qwiic" bus (U15).

The I2C_ISO signal allows the STM32G030 to isolate the ESP32-S3 before turning off power to the ESP32-S3. This is to prevent the unpowered ESP32-S3 from pulling down the I²C bus, and to avoid power leakage through the pull-up resistors.

The VP_EN signal is generated by the ESP32-S3 to enable the peripheral 3.3V regulator. When VP_EN is low, the peripheral regulator is disabled and the "Qwiic" peripheral I²C bus is isolated.

### UART Signal Isolation

Three 74CBTLV1G125 bus switches are used to isolate the three UART signals linking the RockBLOCK 9604 to the ESP32-S3:

- U2: ESP32-S3 TXD1 (IO17) → RockBLOCK TXDI (J4 pin 10). VCC = 3.3V_A
- U16: RockBLOCK RXDO (J4 pin 12) → ESP32-S3 RXD1 (IO18). VCC = RB_VIO (J4 pin 25)
- U9: RockBLOCK TXDO_GNSS (J4 pin 17) → ESP32-S3 RXD2 (IO16). VCC = RB_VIO

The ~OE inputs of all three are driven by RB_~CHG_EN (ESP32-S3 IO21), which is also connected to the RockBLOCK ~CHG_EN input (J4 pin 22). This is to prevent the Shield from pulling those signals down if: the Shield is unpowered; power is provided to the RockBLOCK 9604 directly through its USB connector during (e.g.) a 9604 firmware upgrade. The 74CBTLV1G125 supports partial-power-down (IOFF).

RB_NET_AVAIL (J4 pin 11) and RB_RI (J4 pin 6) are connected directly to the ESP32-S3 (IO40, IO41) without isolation.

RockBLOCK header pins which are not used: 1 VBAT_IN, 7 CTS_O, 8 RTS_I, 13 GPIO2, 14 GPIO6, 15 ADC_IN, 18 GPIO7, 19 GPIO4, 20 GPIO3, 23 SCL, 24 SDA. Pins 3, 5, 9, 21 and 26 are GND.

### RockBLOCK POWER ON

The RB_PWR_ON_IN signal from the TCA9555 port expander (P11) can be used to toggle the 9604 itself on and off. When RB_PWR_ON_IN is driven high, this causes an open-drain FET on the RockBLOCK to pull the 9604 power button connection low. The RockBLOCK FET gate has a 100k pull-down; the extra 10k pull-down on the Shield (R37) prevents the TCA9555 input pull-up from enabling the FET.

If the shield is unpowered, RB_PWR_ON_IN will be low, ensuring the FET is not enabled.

### RockBLOCK Manual Reset

The RockBLOCK 9604 includes a manual reset signal input (J4 pin 4). If the manual reset is driven low, this hard-resets the 9604. The RB_~MR signal from the shield is from a FET (AO3404A, Q5) open-drain output. The manual reset signal will only ever go low when the FET Gate is driven high by the RB_RESET signal from the TCA9555 port expander (P12). The FET Gate has a 10k pull-down (R36). If the Shield is unpowered, the FET Gate will be low and the FET Drain open-circuit.

### Solder Jumpers

| Jumper | Default | Function |
|---|---|---|
| JP1 PWR | Closed | PWR LED (D9) |
| JP2 PER | Closed | PER LED (D8) |
| JP3 MEAS | Closed | Supervisor regulator input - open to measure supervisor-zone current |
| JP4 SHLD | Closed | USB-C shield to GND |
| JP5 I2C | Closed | Main I²C bus pull-ups (R9 / R10) |
| JP6 I2C_PER | Closed | Qwiic bus pull-ups (R13 / R14) |
| JP7 VOL | Closed | Buzzer volume - open and fit a resistor to reduce volume |
| JP8 VU | 3.3V_A | J12 UART connector power: 3.3V_A or 5V |
| JP9 VS | 3.3V_P | J13 SPI connector power: 3.3V_P or 5V |

### PCB

- 4 layers, 1.6 mm. F.Cu: signals + GND pour. In1.Cu: solid GND plane. In2.Cu: 3.3V_A plane, with VIN, VUSB, 5V, 3.3V and 3.3V_P traces routed through it. B.Cu: signals + GND pour
- The USB differential pair (90 Ω) and the 50 Ω RF trace from J9 to J8 were calculated for the JLCPCB JLC7628 4-layer stack-up (0.2104 mm prepreg between L1 and L2, Er 4.4). The stack-up defined in the KiCad board setup (0.1 mm prepreg, Er 4.5) does not currently match
- The SMA / U.FL ground is a separate net (EGND) which is not connected to GND on the PCB
- Most test points and all solder jumpers are on the bottom side

## Work for Claude

### Task 0: Spell check and refine this document

Please check this document for spelling errors.

Please refine this document. If there are aspects of the Shield KiCad design which are not captured here, or are not captured correctly, or simply need more detail, please add it.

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

### Outputs (completed 2026-10-14)

- Task 0: this document
- Task 1: `SparkFun_RockBLOCK_9604_Shield_Power_Block_Diagram.png`
- Task 2: `SparkFun_RockBLOCK_9604_Shield_Connectivity_Diagram.png`
- Task 3: `Design_Review.md`
