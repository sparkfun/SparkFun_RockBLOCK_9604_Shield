# SparkFun RockBLOCK 9604 Shield - Design Notes

## Background

The SparkFun RockBLOCK 9604 Shield is a multi-purpose accessory which mounts on top of the RockBLOCK 9604.

The KiCad 10 design of the Shield (schematic and PCB) is in the `Hardware` folder:

- `../Hardware/SparkFun_RockBLOCK_9604_Shield.kicad_sch` - root schematic sheet (power, MCUs, sensors, storage, display, connectors)
- `../Hardware/IO.kicad_sch` - hierarchical sheet "IO" (TCA9555 I/O expander, RockBLOCK signal isolation, RockBLOCK power / reset control, RGB LED, buzzer, navigation switches, IO connector, microphone, breakouts)
- `../Hardware/SparkFun_RockBLOCK_9604_Shield.kicad_pcb` - 4-layer PCB, 72.0 mm × 72.5 mm, revision v1.0
- `../Hardware/SparkFun_RockBLOCK_9604_Shield.pdf` - schematic PDF
- `../Hardware/production/` - v1.0 fabrication outputs (Gerbers, BOM, positions)

The `docs` folder also contains:

- `SparkFun_RockBLOCK_9604_Shield_Power_Block_Diagram.png` - power architecture diagram
- `SparkFun_RockBLOCK_9604_Shield_Connectivity_Diagram.png` - connector / connectivity diagram
- `RockBLOCK-9604-Data-Sheet.pdf` - RockBLOCK 9604 data sheet (preliminary)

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
    - Initial code will be uploaded via SWD using the 2x5-way 1.27 mm Cortex "Debug" header (J6), thereafter updates over I2C will be possible
    - It controls the power to the other parts via: BUCK_EN (PA0) which enables the main AP63357 Buck regulator; and PWR_~EN (PA1) which drives the active-low ~ON input of the LM66200 power multiplexer and switch (PWR_~EN low = 5V output on). R23 (1M) pulls BUCK_EN up to the supervisor 3.3V rail and R27 (1M) pulls PWR_~EN down to GND. While the STM32 is in reset, being programmed or running its system-memory bootloader (its GPIOs are not driven), the buck and the 5V output therefore stay on, so the ESP32-S3 keeps its power and can update the STM32 firmware over I²C. To turn the power off (sleep, or ~LOW asserted), the STM32 firmware actively drives BUCK_EN low and PWR_~EN high, against the resistors; the high values keep the extra current small (about 3.3 µA each). (Shield v0.1 had R27 100k from BUCK_EN to GND and R23 100k from PWR_~EN to 3.3V, which turned the power off whenever the STM32 pins were not driven, so a firmware update over I²C was not possible. v0.1 boards can be modified: replace the v0.1 R27 with 1M from BUCK_EN (U5 pin 7) to 3.3V, and the v0.1 R23 with 1M from PWR_~EN (U5 pin 8) to GND. Note that on v1.0 the designators are the other way round: R23 is on BUCK_EN and R27 is on PWR_~EN.)
    - From a cold start, the STM32G030 will enable BUCK_EN, then pull PWR_~EN low, to provide power to the other parts
    - The MCP809T-315 reset supervisor (U3, push-pull active-low output, 3.15 V typical threshold) monitors the STM32G030's own 3.3V rail and drives ~LOW (PA3) low when that rail falls below approximately 3.15 V. When ~LOW is asserted, the STM32G030 will disable BUCK_EN, drive PWR_~EN high, and then wait to be reset or for the voltage to recover. If the voltage recovers, the STM32G030 will re-enable power for the other parts. (Note: because the monitored rail is the regulated 3.3V supervisor rail, this only trips when the input supply has fallen to roughly 4 V.)
    - I2C_ISO (PA2) enables the PCA9306 (U7) which connects the supervisor I²C bus to the ESP32-S3 I²C bus
    - IMU_INT1 (PA4) from the LSM6DSOX is used for wake-on-motion
    - PA5 drives the yellow "SUP" status LED (D6) via R3 (2.2k)
    - PB6 / PB7 are SCL_ISO / SDA_ISO (supervisor I²C bus, shared with the IMU)
    - PA7 (ADC input) receives the analog output of the MEMS microphone (U19) for wake-on-sound
    - PA11 (pin 16, MIC_PWR) powers the MEMS microphone. Drive it high to switch the microphone on; low (or high-impedance) to switch it off. Pin 16 is shared with PA9 on this package: keep the default PA11 mapping (SYSCFG PA11_RMP = 0)
    - The STM32G030 system-memory bootloader can be used over I²C1 (PB6 / PB7) at address 0x56 (7-bit), system memory 0x1FFF0000 (ST AN2606 / AN4221), so the ESP32-S3 can update the STM32 firmware. The ESP32 can only reach the STM32 while the MAIN zone is powered (PA0 high, PA1 low) and I2C_ISO (PA2) is high. The bootloader does not drive these pins, so R27, R23 and R6 (the PCA9306 EN pull-up) hold them at those levels during the update. The STM32 application jumps to the bootloader when 0x66 is written to its register 0x06. Example13_PowerSupervisor_Update performs the update. A blank or corrupted STM32 must be programmed over SWD (J6)
    - The WAKE button (SW3) is connected to NRST (net ~WAKE, also on breakout header J15 pin 6 and Debug header J6 pin 10): pressing it resets the STM32G030, causing a cold start (power-up). If pressed while the system is awake, R23 / R27 keep the MAIN-zone power on while NRST is held low, but the firmware startup then turns the MAIN-zone power off and back on (about 750 ms later), so the ESP32-S3 and the 9604 are power-cycled without an orderly 9604 shutdown
    - PB0 and PA12 are spare. They are brought out to breakout header J15 (pins 2 and 3) for user applications. PB0 is ADC-capable (ADC_IN8); PA12 is not an ADC input
    - SWCLK and SWDIO also have test points (TP28, TP29) on the bottom of the board
    - Unused: PA6 and the OSC_IN / OSC_OUT pins (no crystal is fitted; the RTC must run from the internal LSI oscillator)
- ESP32-S3 (U13, ESP32-S3-WROOM-1U-N16R8: 16 MB flash, 8 MB PSRAM)
    - The ESP32-S3 is the main microcontroller
    - It will be programmed with code developed in either the Arduino IDE or the Espressif IDF
    - The code will be uploaded via USB (native USB on IO19 / IO20, USB-C connector J3). RESET (SW1, on EN) and BOOT (SW2, on IO0) buttons are provided. ~RESET and ~BOOT are also on breakout header J15 (pins 4 and 5) so external buttons can be connected
    - The ESP32 provides WiFi and BLE communication. The -1U module has a U.FL antenna connector: a short U.FL pigtail links the module to J9 (U.FL) on the Shield, which connects via a 50 Ω coplanar trace to the edge-mount SMA connector J8
    - An I²C bus links the ESP32-S3 and the STM32G030 (via the PCA9306 U7). The ESP32-S3 can instruct the STM32G030 to place the combined system into sleep: for a pre-defined interval; until woken by the IMU (motion); or until woken by the microphone (sound)

### ESP32-S3 pin allocation

| GPIO | Signal | Function |
|---|---|---|
| EN | ~RESET | RESET button SW1, 10k pull-up R21, 1.0 µF C28 |
| IO0 | ~BOOT | BOOT button SW2 |
| IO1 / IO2 | EXT_~CS_1 / EXT_~CS_2 | External SPI chip selects (J13 pins 5 / 6) |
| IO4 | VP_EN | Peripheral 3.3V_P regulator enable + Qwiic I²C isolator enable (10k pull-down R26) |
| IO5 / IO6 / IO7 / IO15 | eP_BUSY / eP_~RES / eP_D/~C / eP_~CS | e-Paper display control |
| IO8 / IO9 | SDA / SCL | Main I²C bus |
| IO10 | SD_~CS | microSD chip select (10k pull-up) |
| IO11 / IO12 / IO13 | PICO / SCLK / POCI | Shared SPI bus: microSD, e-Paper, external SPI (J13) |
| IO14 | ADC | IO connector J2 pin 2 (note: ADC2 channel) |
| IO16 | RXD2 | RockBLOCK TXDO_GNSS (via 74CBTLV1G125 U9, enabled by RB_ISO) |
| IO17 | TXD1 | RockBLOCK TXDI (via 74CBTLV1G125 U2, enabled by RB_ISO) |
| IO18 | RXD1 | RockBLOCK RXDO (via 74CBTLV1G125 U16, enabled by RB_ISO) |
| IO19 / IO20 | USB D− / D+ | USB-C J3 (DT1042-04SO ESD protection D3) |
| IO21 | RB_~CHG_EN | RockBLOCK ~CHG_EN (J4 pin 22) |
| IO38 | IMU_INT2 | LSM6DSOX INT2 |
| IO39 | GPIO_~INT | TCA9555 interrupt (open drain, no external pull-up) |
| IO40 | NET_AVAIL | RockBLOCK Network Available (J4 pin 11, via 74CBTLV1G125 U14, enabled by RB_ISO) |
| IO41 | RI | RockBLOCK Ring Indicator (J4 pin 6, via 74CBTLV1G125 U18, enabled by RB_ISO) |
| IO42 | SD_DET | microSD card detect (10k pull-down) |
| IO43 / IO44 | TXD0 / RXD0 | UART0, JST connector J12 |
| IO47 / IO48 | IO47 / IO48 | Spare, 0.1" header J14 |
| IO3, IO45, IO46 | - | Not connected (strapping pins) |
| IO35 / IO36 / IO37 | - | Not connected (used by the octal PSRAM) |

### TCA9555 I/O expander (U17, I²C address 0x20)

The TCA9555 is powered from 3.3V_A (MAIN zone). Its interrupt output (GPIO_~INT) goes to ESP32-S3 IO39. Input pins have internal 100k pull-ups.

| Pin | Signal | Function |
|---|---|---|
| P00 - P04 | LEFT / DOWN / CENTER / RIGHT / UP | Navigation push switches SW6 / SW7 / SW8 / SW9 / SW10 (to GND) |
| P05 | RB_PWR | "RB_PWR" push button SW4 (to GND), also on breakout header J15 pin 7 |
| P06 | IO6 | IO connector J2 pin 3 |
| P07 | IO7 | IO connector J2 pin 4 |
| P10 | BUZZER | Buzzer driver FET Q2 gate (100 Ω series, 10k pull-down) |
| P11 | RB_PWR_ON_IN | RockBLOCK On/Off input (J4 pin 16, 10k pull-down R37) |
| P12 | RB_RESET | RockBLOCK manual reset FET Q5 gate (100 Ω series, 10k pull-down) |
| P13 / P14 / P15 | RGB_B / RGB_R / RGB_G | RGB LED D1 anodes (R38 1k / R33 2.2k / R34 1k series resistors) |
| P16 | RB_ISO | ~OE of the five RockBLOCK signal switches U2 / U9 / U14 / U16 / U18. High (the default, from the TCA9555 internal pull-up) = isolated; low = connected |
| P17 | IO17 | IO connector J2 pin 5 |

## Power

The Shield is designed to have a low-power "sleep" current draw of under 100 µA. This is achieved by the STM32G030 power supervisor turning off power to the ESP32-S3, the RockBLOCK and peripherals, and the STM32G030 being in a low-power sleep state. See below for the sleep currents measured on the Shield v0.1 prototype.

The Shield can be powered from USB-C (5.0 VDC) or a 2.1/5.5 mm barrel jack (J5). The barrel jack input range is 7 V - 30 V (the AP63357 is rated to 32 V). The barrel jack input is protected by a resettable PTC fuse (F1: 33 V, 1.0 A hold, 1.8 A trip) followed by a 33 V-standoff unidirectional TVS diode (D16) from VIN to GND. A reversed supply forward-biases D16 until F1 trips.

The barrel jack input (before F1) is also brought out to a 2-way 0.1" header, J16: pin 1 = barrel jack positive (unfused), pin 2 = GND. J16 can be used as an alternative 7 V - 30 V power input in place of the barrel jack; power from J16 still passes through F1 and D16. Anything powered from J16 is upstream of F1 and is not protected by it.

The design is divided into three power zones (labelled in the schematic):

- SUPERVISOR (3.3V net): always powered when any input is present. STM32G030, MCP809T, LSM6DSOX IMU, MEMS microphone (switched by STM32 PA11), PCA9306 U7 (supervisor side), Debug header, SUP LED
- MAIN (5V and 3.3V_A nets): switched by the STM32G030 via BUCK_EN and PWR_~EN. RockBLOCK 9604, ESP32-S3, TCA9555, MS8607, PCA9306 U15 (ESP32 side), RockBLOCK signal switches U2 / U9 / U14 / U16 / U18, IO connectors J2 / J12 / J14, PWR LED
- PERIPHERAL (3.3V_P net): switched by the ESP32-S3 via VP_EN. microSD, e-Paper, external SPI (J13), Qwiic (J7 / J11), buzzer, PER LED

A low-dropout low-current high-input-voltage linear regulator (RT9058-33, U4: 36 V max input, 100 mA, 2 µA quiescent current) provides power to the STM32G030 power supervisor. It is fed from both VIN (barrel jack) and VUSB through a diode-OR (BAS16J D4 / D5), so the supervisor runs from either source. Solder jumper JP3 "MEAS" (normally closed) is in series with the regulator input, allowing the supervisor-zone current to be measured. The regulator has very low quiescent current, to minimise power draw while the STM32G030 is in a low power sleep state.

The RockBLOCK 9604 is provided with 5V power (J4 pin 2) via the LM66200 power multiplexer and switch (U11). The LM66200 inputs are connected to: USB (USB-C) 5.0V power (VIN1); and an AP63357DV Buck (switching) regulator (VIN2). The LM66200 automatically selects the higher of the two inputs. A switching regulator was used to provide the 0.5A needed by the RockBLOCK when the Shield is powered by the barrel jack. The Buck regulator is configured to output 5.16V (R1 = 180k, R2 = 33k, VREF = 0.8 V, 6.8 µH inductor L3), slightly higher than the 5.0V from USB. This is to prevent the LM66200 from oscillating rapidly between two near-identical 5.0V sources. With 1% resistors the buck output will be in the range 5.08 V - 5.25 V.

The Buck regulator has very low quiescent current draw when it is disabled by the STM32G030 power supervisor (BUCK_EN low): 3 µA maximum shutdown current. The AP63357 Power Good output is not used.

The switched 5V output of the LM66200 also feeds two RT9080-3.3 LDOs (600 mA, 5.5 V max input):

- U10 generates 3.3V_A for the ESP32-S3 and other MAIN-zone parts. Its EN pin is tied to 5V, so it is on whenever the LM66200 output is on.
- U12 generates 3.3V_P for the PERIPHERAL zone. Its EN pin is driven by VP_EN from ESP32-S3 IO4 (10k pull-down, so the peripheral rail defaults to off).

Indicator LEDs: PWR (red D9, on 3.3V_A, disable by opening JP1); PER (blue D8, on 3.3V_P, disable by opening JP2); SUP (yellow D6, driven by STM32 PA5).

Test points are provided for each rail: TP11 VUSB, TP20 5.16V (buck output), TP21 SUP (3.3V), TP18 MAIN (3.3V_A), TP19 PER (3.3V_P).

The supervisor 3.3V rail is also brought out on breakout header J15 pin 1. It is provided by the RT9058 (U4), so it must only be used for low-current loads such as pull-up resistors: more than a few mA can overheat the regulator when the Shield is powered from the barrel jack.

## Peripherals

### LSM6DSOX IMU

This simple, low power IMU (U8, I²C address 0x6B) can be configured over I²C by the ESP32 (via the PCA9306 U7) or by the STM32G030 directly. It will be configured to provide a wake-on-motion interrupt. IMU_INT1 will be used to wake the STM32G030 from deep sleep. IMU_INT2 is connected to ESP32-S3 IO38.

The IMU is powered by the same linear regulator as the STM32G030 power supervisor, and shares the supervisor I²C bus (SCL_ISO / SDA_ISO, 2.2k pull-ups R11 / R12). The schematic notes a typical current of 26 µA in low-power mode at 52 Hz.

### MEMS Microphone

A ZTS6117 analog MEMS microphone (U19) is included for wake-on-sound. Its output (MIC) goes directly to STM32G030 PA7 (ADC input); there is no gain stage. It is powered from STM32G030 PA11 (net MIC_PWR), with C59 (0.1 µF) decoupling, so the STM32 can switch it on only while it is listening. Data sheet values: 1.5 - 3.6 V supply, 120 µA typical (200 µA maximum) supply current, -42 dBV/Pa sensitivity, 59 dB(A) SNR, 400 Ω output impedance. The STM32G030 has no analog comparator and its ADC does not run in Stop mode, so wake-on-sound means waking periodically, powering the microphone, sampling PA7 for a short time and returning to sleep. Allow the microphone time to start up (and C59 to charge) after MIC_PWR goes high before sampling. Without a gain stage only loud sounds can be detected.

### microSD

A microSD socket (J10, friction fit) is provided, connected to the ESP32-S3 via SPI. The socket is powered by the peripheral regulator (3.3V_P). Power can be enabled and disabled by the ESP32-S3 (VP_EN), but note that this rail is shared with the e-Paper display, external SPI and Qwiic connectors and the buzzer. SD_~CS, PICO and POCI have 10k pull-ups to 3.3V_P. Card detect (SD_DET, IO42) has a 10k pull-down. DAT1 and DAT2 are not connected. A DF5A5.6LFU ESD array (D10) protects the SPI lines.

### e-Paper display

An 18-way 0.5 mm pitch FPC connector (J1, bottom contact, hinged; v1.0 uses a reverse-numbered symbol and footprint: pin 1 = GDR ... pin 18 = VCOM, with each signal on the same physical contact as on v0.1) and voltage generation circuitry (boost converter L1 / Q1 / D2 / D7 / D11 generating VGH and VGL) for a small e-Paper display is included. The display uses the shared SPI bus plus eP_~CS (IO15), eP_D/~C (IO7), eP_~RES (IO6) and eP_BUSY (IO5), and is powered from 3.3V_P. The e-Paper display allows information to be displayed even while the Shield is powered down. The intent is that the Shield could: wake periodically, check for the arrival of a new Iridium SBD message, display that message on the e-Paper display, return to sleep. The message will remain visible while the Shield is in a low power sleep state.

The display will be the GDEM0097T61 0.97" e-Paper display by GoodDisplay:

https://www.good-display.com/product/486.html

### MS8607 Pressure, Humidity & Temperature Sensor

The MS8607 (U1) has been used on previous SparkFun products. It operates reliably at atmospheric pressures as low as 10 mbar (range 10 - 2000 mbar, 0 - 100 %RH, -40 to +85 °C). It is powered from 3.3V_A (MAIN zone) and is on the main I²C bus at addresses 0x76 (pressure and temperature) and 0x40 (humidity).

### Beeper

A beeper / buzzer (BZ1, 9 mm SMD) is included to (e.g.) alert the user when a new Iridium SBD message arrives. The buzzer is powered from 3.3V_P and switched by an AO3404A N-FET (Q2) with a flyback diode (D12). The FET is controlled by one GPIO pin (P10) of the TCA9555 I²C port expander. Solder jumper JP7 "VOL" (normally closed) can be opened and a 100 - 1000 Ω resistor fitted to reduce the volume.

### Navigation Switches

Five individual push switches are included for user interaction, arranged as a navigation pad: SW6 LEFT (P00), SW7 DOWN (P01), SW8 CENTER (P02), SW9 RIGHT (P03) and SW10 UP (P04). They switch to GND and use the TCA9555 internal pull-ups. (v0.1 used a single 5-way navigation switch, SW5, on the same TCA9555 pins, so the software is unchanged.)

A separate "RB_PWR" push button (SW4) is connected to TCA9555 P05.

The board also has RESET (SW1, ESP32-S3 EN), BOOT (SW2, ESP32-S3 IO0) and WAKE (SW3, STM32G030 NRST) buttons.

### Peripheral Connections

Two SparkFun "Qwiic" I²C connectors (J7, J11, JST-SH 1.0 mm 4-way) are provided for external peripherals. Power comes from the switched peripheral regulator (3.3V_P). The Qwiic bus (SCL_QWIIC / SDA_QWIIC) is connected to the main I²C bus via a PCA9306 (U15), enabled by VP_EN. It has its own 2.2k pull-ups (R13 / R14) which can be removed by cutting JP6 "I2C_PER".

A 7-way JST-GH (1.25 mm, locking) connector (J13) allows the connection of external SPI peripherals. Power comes from the switched peripheral regulator (3.3V_P) by default; jumper JP9 "VS" can be changed to select 5V instead. Two Chip Select signals are provided (IO1, IO2). The pinout mimics the pinout of the Pixhawk UAV Flight Controller: 1 VCC, 2 SCLK, 3 POCI (MISO), 4 PICO (MOSI), 5 ~CS1, 6 ~CS2, 7 GND.

A 4-way JST-GH connector (J12) allows connection to the ESP32-S3 UART0 Tx (IO43) and Rx (IO44) pins for 3.3V UART communication: 1 VCC, 2 TXD0, 3 RXD0, 4 GND. Power comes from the ESP32-S3 3.3V regulator (3.3V_A) by default; jumper JP8 "VU" can be changed to select 5V instead.

A 6-way JST-GH connector (J2) allows connection to: one ESP32-S3 ADC-capable GPIO pin (IO14); three TCA9555 port expander pins (P06, P07, P17). Pinout: 1 3.3V_A, 2 ADC, 3 IO6, 4 IO7, 5 IO17, 6 GND.

A 4-way 0.1" header (J14) provides the spare ESP32-S3 GPIO pins IO47 and IO48: 1 3.3V_A, 2 IO47, 3 IO48, 4 GND.

An 8-way 0.1" breakout header (J15) provides: 1 3.3V (supervisor rail, low-current loads only - see Power), 2 PB0 (STM32G030), 3 PA12 (STM32G030), 4 ~RESET (ESP32-S3 EN), 5 ~BOOT (ESP32-S3 IO0), 6 ~WAKE (STM32G030 NRST), 7 RB_PWR (TCA9555 P05), 8 GND. The ~RESET, ~BOOT, ~WAKE and RB_PWR pins are in parallel with the on-board buttons, so external buttons (to GND) can be connected. ~RESET, ~BOOT and RB_PWR are in the MAIN zone and only work while the MAIN zone is powered.

A 2-way 0.1" header (J16) provides the unfused barrel jack input: 1 VIN (before F1), 2 GND. See Power.

DF5A5.6LFU ESD arrays protect the signals on J2 (D13), J12 (D15) and J13 (D14).

### RGB LED

A 5050 RGB LED (D1) is included to provide visual feedback. Note: this contains three discrete LEDs (common cathode). It is not a one-wire LED with built-in controller. The anodes are driven by the TCA9555 port expander (P13 blue, P14 red, P15 green) via current-limiting resistors. Because the TCA9555 is powered from 3.3V_A, the LEDs can remain lit while the ESP32-S3 is in its own deep-sleep state (provided the STM32G030 keeps the MAIN zone powered). They will go out when the STM32G030 removes power for a system sleep.

## Other Notes

### Sleep Current

The two-microcontroller design is to achieve the lowest possible sleep current. The STM32G030 can disable power to the ESP32-S3, the RockBLOCK and all peripherals, and then place itself into a sleep state, to minimise current draw as much as possible. In system sleep only the SUPERVISOR zone (RT9058, MCP809T, STM32G030, LSM6DSOX) plus the shutdown currents of the AP63357 and LM66200 should draw current: an estimated 15 - 40 µA. On v1.0 (and on v0.1 boards modified as described above), add about 6.6 µA for the R23 / R27 1M pull resistors, which the STM32 drives against during sleep (BUCK_EN low, PWR_~EN high). The microphone is unpowered unless the STM32 switches it on; periodic listening adds roughly (STM32 run current + 120 µA) × duty cycle, e.g. about 15 - 20 µA for 100 ms every 10 s.

Measured sleep currents (v0.1 board modified with the v1.0 1M BUCK_EN / PWR_~EN pull resistors, see "Board Revisions"; supervisor firmware as shown; current measured with an ammeter in series with the USB-C or barrel jack supply):

| Test | Supervisor firmware | USB-C 5.0V | Barrel jack 7V | Barrel jack 30V |
| :--- | :---: | :---: | :---: | :---: |
| Example12 sleep: IMU powered down, wake-on-motion and wake-on-sound disabled | v1.0 | - | 97 µA | 98 µA |
| Example12 sleep: as above | v1.1 | 100 µA | 19 µA | 20 µA |
| Example14 sleep: wake-on-sound enabled (microphone powered, ADC running) | v1.0 | - | 484 µA | 484 µA |
| Example14 sleep: as above | v1.1 | 487 µA | 406 µA | 407 µA |
| Example15 sleep: wake-on-motion enabled (IMU accelerometer at 52 Hz, low-power mode) | v1.0 | - | 44 µA | 45 µA |
| Example15 sleep: as above | v1.1 | 126 µA | 44 µA | 45 µA |

- With supervisor firmware v1.0, the Example12 and Example14 sleep currents include about 75 - 80 µA flowing through the IMU_INT1 line (PA4, U5 pin 11). When no interrupt is routed to INT1, the LSM6DSOX does not drive the pin: it connects an internal pull-down instead (PD_DIS_INT1 = 0 in I3C_BUS_AVB, the default). Firmware v1.0 enables the STM32 internal pull-up on PA4, so the two resistors fight and INT1 sits at about 0.62 V. Firmware v1.1 has no pull-up on PA4: INT1 is held at 0 V and no current flows. Updating from v1.0 to v1.1 reduced the barrel jack sleep current by 78 µA for both Example12 and Example14. Example15 is not affected (44 - 45 µA with both versions), because it routes the wake-up interrupt to INT1 and the IMU drives INT1 high. All boards should be updated to firmware v1.1 (Example13_PowerSupervisor_Update)
- The Example15 current is mostly the IMU accelerometer running for wake-on-motion (about 26 µA in low-power mode at 52 Hz)
- Barrel jack: the input voltage (7V or 30V) makes almost no difference. In sleep, everything is powered by the RT9058 linear regulator, whose input current is its output current plus its 2 µA quiescent current, whatever the input voltage
- USB-C: the sleep current is about 80 - 81 µA higher than with the barrel jack, in all three tests, so it is a fixed load on VUSB which does not depend on the sleep mode. Investigation so far (not yet resolved):
    - The current at JP3 "MEAS" (the supervisor regulator input) is 18 µA during the USB-C sleep, the same as with the barrel jack. So the extra current is drawn from VUSB upstream of JP3, not by the supervisor zone
    - It is not the USB-C CC pull-downs: there is no voltage across the 5.1k CC resistors. Disconnecting the USB data lines makes no difference
    - It scales with the voltage (100 µA total at 5.0 V, 92 µA at 4.5 V): about 61k from VUSB to GND. A TVS or ESD diode leakage would change much more steeply with the voltage
    - 61.5k is measured from VUSB to GND with the board unpowered
    - Only J3 (VBUS), TP11, D3 pin 5 (DT1042-04SO), D5 and U11 pin 3 (LM66200 VIN1) are on the VUSB net. There is no resistor on it, so the leak is inside one of these parts or is an unintended path (e.g. flux residue)
    - Next steps: confirm the reading in both meter polarities with JP3 open; clean around J3, D3 and U11 and re-measure; measure from VUSB to the neighbouring nets (CC1, CC2, D+, D-, J3 shield); then remove D3, then lift U11 pin 3
- USB-C: the voltage drop across the ammeter (its burden voltage) can make VUSB dip below about 4V when the ESP32-S3 draws more current (for example when the ESP32-S3 is reset to upload code). The supervisor then sees LOW from the MCP809 and powers everything down. When measuring the USB-C current, use a low-burden range, or short the ammeter while the ESP32-S3 is awake

The RockBLOCK has on-board supercapacitors (see its data sheet), so it can keep running for a while after the Shield removes 5V. Before requesting sleep, the ESP32 should switch the 9604 off (PWR_ON_IN pulse or AT command) and wait for it to shut down, then set RB_ISO high. After a long sleep, allow time for the RockBLOCK's supercapacitors to recharge (its input current is limited to 470 mA) before using the 9604.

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

Five 74CBTLV1G125 bus switches isolate the RockBLOCK 9604 signals from the ESP32-S3:

- U2: ESP32-S3 TXD1 (IO17) → RockBLOCK TXDI (J4 pin 10). VCC = 3.3V_A
- U16: RockBLOCK RXDO (J4 pin 12) → ESP32-S3 RXD1 (IO18). VCC = 3.3V_A
- U9: RockBLOCK TXDO_GNSS (J4 pin 17) → ESP32-S3 RXD2 (IO16). VCC = 3.3V_A
- U14: RockBLOCK NET_AVAIL (J4 pin 11) → ESP32-S3 IO40. VCC = 3.3V_A
- U18: RockBLOCK RI (J4 pin 6) → ESP32-S3 IO41. VCC = 3.3V_A

The ~OE inputs of all five are driven by RB_ISO from TCA9555 P16. At power-up the TCA9555 pins are inputs with internal pull-ups, so RB_ISO is high and the switches are off. Firmware drives RB_ISO low to connect the RockBLOCK signals, and high again before sleep or whenever the RockBLOCK's own USB-C serial port is in use. When 3.3V_A is off, the switches are unpowered and off; the 74CBTLV1G125 supports partial-power-down (IOFF), so a powered RockBLOCK (for example one connected to its own USB-C during a 9604 firmware upgrade) cannot drive current through them into the unpowered ESP32. J4 pin 25 (VIO) is not used.

RB_~CHG_EN (ESP32-S3 IO21) connects only to the RockBLOCK ~CHG_EN input (J4 pin 22).

The CBT switches only pass a high level of about 2.3 - 2.5 V. Enable the ESP32 internal pull-ups on RXD1 (IO18), RXD2 (IO16), NET_AVAIL (IO40) and RI (IO41) so these inputs reach a full 3.3 V.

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

### Board Revisions

Changes from v0.1 to v1.0:

- BUCK_EN / PWR_~EN pull resistors:
    - R23: 1M pull-up from BUCK_EN to the supervisor 3.3V rail (v0.1: R27, 100k from BUCK_EN to GND)
    - R27: 1M pull-down from PWR_~EN to GND (v0.1: R23, 100k from PWR_~EN to 3.3V)
    - Together, these keep the MAIN-zone power on while the STM32G030 is in reset or running its system-memory bootloader, so the ESP32-S3 can update the STM32 firmware over I²C (see the STM32G030 notes above). Tested on a modified v0.1 board: the update worked every time with both the Arduino and the ESP-IDF Example13_PowerSupervisor_Update
- The 5-way navigation switch (SW5) is replaced by five individual push switches (SW6 - SW10), on the same TCA9555 pins (P00 - P04)
- New 8-way breakout header J15: 3.3V, PB0, PA12, ~RESET, ~BOOT, ~WAKE, RB_PWR, GND. It replaces the v0.1 test points TP7 (RESET), TP8 (BOOT), TP9 (WAKE) and TP10 (RB_PWR)
- New 2-way header J16: unfused barrel jack input and GND
- New SWD test points TP28 (SWCLK) and TP29 (SWDIO)
- RGB LED red resistor R33: 2.2k (v0.1: 4.7k)
- e-Paper connector J1: reverse-numbered symbol and footprint (pin 1 = GDR ... pin 18 = VCOM). The signal on each physical contact is unchanged

### PCB

- 4 layers, 1.6 mm. F.Cu: signals + GND pour. In1.Cu: solid GND plane. In2.Cu: 3.3V_A plane, with VIN, VUSB, 5V, 3.3V and 3.3V_P traces routed through it. B.Cu: signals + GND pour
- The USB differential pair (90 Ω) and the 50 Ω RF trace from J9 to J8 were calculated for the JLCPCB JLC7628 4-layer stack-up (0.2104 mm prepreg between L1 and L2, Er 4.4). The stack-up defined in the KiCad board setup (0.1 mm prepreg, Er 4.5) does not currently match
- The SMA / U.FL ground is a separate net (EGND) which is not connected to GND on the PCB
- All test points and all solder jumpers are on the bottom side
