# Adapting the SparkFun Iridium 9604 Library Examples

Here is a summary of how to adapt the [SparkFun_Iridium_9604_Library](https://github.com/sparkfun/SparkFun_Iridium_9604_Library) examples so they will run directly on the SparkFun RockBLOCK 9604 Shield.

The library examples are written for a generic host connected to the Iridium 9604 by a UART. On the Shield:

* The host is an ESP32-S3 (ESP32-S3-WROOM-1U-N16R8)
* The 9604 UART is on ESP32-S3 GPIO17 (TX) and GPIO18 (RX)
* The RockBLOCK signals pass through bus switches which are **off** at power-up. They must be switched on (TCA9555 P1_6 RB_ISO driven low) before the 9604 can be reached
* The 9604 PWR_ON and RESET_N signals are driven through the TCA9555 I2C port expander, not by ESP32-S3 GPIO pins
* The Qwiic connectors (for the external RTK GNSS used by Examples 15 and 16) are on a switched power rail (VP_EN)

The sections below describe each of these, with skeleton code for Arduino and ESP-IDF. In summary:

| Change | Which examples |
| --- | --- |
| [ESP32-S3 Target](#esp32-s3-target) | All |
| [UART Signal Isolation](#uart-signal-isolation): drive RB_ISO low | All |
| [UART Pins](#uart-pins): TX GPIO17, RX GPIO18, RX pull-up | All |
| [PWR_ON and RESET_N](#pwr_on-and-reset_n): pin write callbacks | Satellite_Example5_Sleep, and any code which uses `modulePowerOn()`, `hwReset()` or `hwEmergencyShutdown()`. Recommended for all |
| [LTE-M Registration](#lte-m-registration): wait for the 9604 to register on the network | Example5 to Example10 and Example12 to Example17 (the examples which check `getOperator()`) |
| [Console Input](#console-input): Serial Monitor line ending | Arduino Example5, Example6, Example8 and Example10 |
| [Qwiic I2C Bus](#qwiic-i2c-bus): VP_EN high, SDA GPIO8, SCL GPIO9 | Example15 and Example16 |

The Shield's own [Example20_9604_NMEA_RMC](../examples/Example20_9604_NMEA_RMC) (Arduino and [ESP-IDF](../idf_examples/Example20_9604_NMEA_RMC)) is a complete, working example of all of the 9604 changes. Two of the library examples have also been adapted completely, and use the e-Paper display too:

| Shield example | Library example | Also shows |
| --- | --- | --- |
| [Example22_9604_Ping](../examples/Example22_9604_Ping) ([ESP-IDF](../idf_examples/Example22_9604_Ping)) | Example8_Ping | [LTE-M Registration](#lte-m-registration), [Console Input](#console-input) |
| [Example23_9604_GNSS_NTRIP_Caster](../examples/Example23_9604_GNSS_NTRIP_Caster) ([ESP-IDF](../idf_examples/Example23_9604_GNSS_NTRIP_Caster)) | Example15_GNSS_NTRIP_Caster_With_Callbacks | [LTE-M Registration](#lte-m-registration), [Qwiic I2C Bus](#qwiic-i2c-bus), [Using the e-Paper Display](#using-the-e-paper-display) |

## Default State of the RockBLOCK Control Signals

The Shield hardware keeps the RockBLOCK safe while these signals are not driven, so the library examples will not accidentally turn off or reset the 9604:

* **RB_PWR_ON_IN** (TCA9555 P1_1): at power-up the TCA9555 pins are inputs with 100k pull-ups. The 10k pull-down (R37) holds RB_PWR_ON_IN low, so the RockBLOCK FET stays off and the 9604 power is not toggled
* **RB_RESET** (TCA9555 P1_2): the gate of FET Q5 is held low by its 10k pull-down, so RB_~MR is not pulled low and the 9604 is not reset
* **RB_~CHG_EN** (ESP32-S3 GPIO21): GPIO21 is an undriven input after reset. The RockBLOCK pulls ~CHG_EN low internally, so its supercapacitor charger is enabled. (Do not use GPIO21 for anything else - e.g. as an I2C pin)

When the STM32G030 power supervisor turns on the MAIN power zone, the RockBLOCK receives 5V, charges its supercapacitors and the 9604 turns itself on.

**The supercapacitors:** the 9604 does not respond until the RockBLOCK supercapacitors have charged - allow approximately 10 seconds after power-up. The library examples wait for a key press before they begin, which is usually long enough. Note: the 9604 does not always turn itself on. If it was powered down with `AT+CPWROFF` (`modulePowerOff()`, as in Satellite_Example5_Sleep) while the supercapacitors kept it powered, it stays off until PWR_ON is pulsed (`modulePowerOn()` - see [PWR_ON and RESET_N](#pwr_on-and-reset_n)).

## ESP32-S3 Target

### Arduino

In the Arduino IDE, select:

* Board: **"ESP32S3 Dev Module"** (espressif/arduino-esp32 v3.x)
* USB CDC On Boot: **"Enabled"** - so `Serial` (the Serial Monitor) is the native USB port on the Shield's USB-C connector
* Flash Size: **"16MB"**
* PSRAM: **"OPI PSRAM"**

### ESP-IDF

The library ESP-IDF examples are configured for the original ESP32. For the Shield:

1. Select the ESP32-S3 target: `idf.py set-target esp32s3` (this deletes the existing `sdkconfig` and `build` folder)
2. Add these lines to the example's `sdkconfig.defaults` (before `set-target`, or delete `sdkconfig` afterwards - `sdkconfig.defaults` is only used when a new `sdkconfig` is created):

```
CONFIG_IDF_TARGET="esp32s3"
CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y
# Console on the native USB port (USB-C connector)
CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y
```

Keep `CONFIG_FREERTOS_HZ=1000`.

3. Set the UART pins in menuconfig - see [UART Pins](#uart-pins)

**The console input:** most of the library ESP-IDF examples wait for a key press ("Press any key to begin") and some read text from the console. They read `stdin` with `fgetc()`, without blocking. With the console on the USB Serial/JTAG port, and without its driver installed, a non-blocking read of `stdin` never returns any data - so the examples would wait for ever. (Installing the USB Serial/JTAG driver caused an interrupt watchdog reset on ESP-IDF v6.1 - see the Shield's Example06_Serial1Loopback.) Replace `consoleRead()` (in the "Example helpers" at the top of each `main.cpp`) with a version which reads the USB Serial/JTAG receive FIFO directly:

```
#include "hal/usb_serial_jtag_ll.h"

// Read one character from the console (USB Serial/JTAG), without blocking. Returns -1 if nothing is available
[[maybe_unused]] static int consoleRead(void)
{
    uint8_t c;
    if (usb_serial_jtag_ll_read_rxfifo(&c, 1) == 1)
        return c;
    return -1;
}
```

Without the driver, the console only sends its output when a line is complete. Text printed without a new line (e.g. the progress dots "...") appears when the line ends. If you need it straight away, add `fsync(fileno(stdout));` (`#include <unistd.h>`) after `fflush(stdout);`.

Alternatively, leave the console on UART0 (the ESP-IDF default for the ESP32-S3) and connect a 3.3V USB-serial adapter to the 4-way JST connector J12 (TXD0 GPIO43, RXD0 GPIO44). The examples then run without the `consoleRead()` change. (Flash the ESP32-S3 over the USB-C connector as normal.)

## PWR_ON and RESET_N

The Iridium 9604 PWR_ON pin controls its power. It is designed to be connected to a pushbutton which can: toggle the power (short press); perform an emergency shutdown (long press). The RockBLOCK 9604 includes a FET interface. The FET Gate (PWR_ON_IN) is driven high (3.3V) to replicate the power button press.

The RESET_N pin is used to perform a hardware reset of the 9604. A software reset is preferred. RESET_N should only be used as a last resort. The RockBLOCK 9604 includes a reset supervisor; the MR (Manual Reset) pin is driven low to perform the hardware reset.

On the Shield, RB_PWR_ON_IN and RB_~MR are driven through a TCA9555 I2C port expander (address 0x20, on the main I2C bus: SDA GPIO8, SCL GPIO9):

| TCA9555 | Pin number in the libraries | Net | Function |
| --- | --- | --- | --- |
| P1_1 | 9 | RB_PWR_ON_IN | High pulls the 9604 PWR_ON low (FET on the RockBLOCK) |
| P1_2 | 10 | RB_RESET | High pulls the RockBLOCK ~MR low (FET on the Shield). The RockBLOCK TPS3808 supervisor then holds RESET_N low (plus ~300 ms) |
| P1_6 | 14 | RB_ISO | The ~OE input of the 74CBTLV1G125 bus switches which connect the RockBLOCK serial and Network Available signals to the ESP32-S3. Your code must enable these (drive RB_ISO low) before calling `begin()` |

(Both the SparkFun I2C Expander Arduino Library and the Espressif `esp_io_expander_tca95xx_16bit` component number Port 0 as pins 0 - 7 and Port 1 as pins 8 - 15.)

The 9604 PWR_ON and RESET_N pins are not connected to the ESP32-S3, so do not pass GPIO pins to the library constructor:

* Arduino: `SFE_IRIDIUM_9604 myModule;` - as in the examples
* ESP-IDF: leave "PWR_ON GPIO" set to -1 in menuconfig ("Example Configuration")

Instead, give the library two pin write callbacks: `setPowerOnPinWriteCallback()` and `setResetPinWriteCallback()`. The library passes `state`: the level the 9604 pin should see (`false` = pull it low; `true` = release it). Driving the TCA9555 pin high pulls the 9604 pin low, so the callbacks invert `state`. For example (using your preferred TCA9555 library):

```
void powerOnPinWrite(bool state) { expander.digitalWrite(PIN_P1_1, !state); } // High = PWR_ON low
void resetPinWrite(bool state) { expander.digitalWrite(PIN_P1_2, !state); }   // High = RESET_N low
...
SFE_IRIDIUM_9604 myModule; // No GPIO pins
...
myModule.setPowerOnPinWriteCallback(&powerOnPinWrite);
myModule.setResetPinWriteCallback(&resetPinWrite);
```

The callbacks are used by `modulePowerOn()` (PWR_ON low for 200 ms: turn on), `hwReset()` (RESET_N low for 200 ms) and `hwEmergencyShutdown()` (PWR_ON low for 20 s) - and by `begin()` if it needs to power-cycle the module (PWR_ON low for 3.2 s to turn the 9604 off, then a short pulse to turn it on). To turn the 9604 off, `modulePowerOff()` (`AT+CPWROFF`) is preferred: it does not use PWR_ON. Full Arduino and ESP-IDF code is in the next section.

Configure RB_PWR_ON_IN and RB_RESET as outputs, driven low, before the callbacks are used. Set each pin's level low *before* making it an output, so it does not glitch high: a glitch on RB_PWR_ON_IN could toggle the 9604 power; a glitch on RB_RESET could reset it.

## UART Signal Isolation

Five 74CBTLV1G125 bus switches connect the RockBLOCK signals to the ESP32-S3: TXDI (from ESP32-S3 GPIO17), RXDO (to GPIO18), TXDO_GNSS (to GPIO16), NET_AVAIL (to GPIO40) and RI (to GPIO41). Their ~OE inputs are driven by RB_ISO (TCA9555 P1_6). At power-up the TCA9555 pins are inputs with internal pull-ups, so RB_ISO is high and **the RockBLOCK is disconnected**. Without the changes below, every library example reports "Unable to communicate with the Iridium 9604".

Your code must make P1_6 an output and drive it low before calling `begin()`. (Drive it high again before sleep, or whenever the RockBLOCK's own USB-C serial port is in use.)

Start the 9604 UART *before* driving RB_ISO low (see [UART Pins](#uart-pins)), so the ESP32-S3 TX pin is already driving the RockBLOCK TXDI high (idle) when the switch connects them.

### Arduino

This uses the [SparkFun I2C Expander Arduino Library](https://github.com/sparkfun/SparkFun_I2C_Expander_Arduino_Library) v1.0.3 or later (which adds 16-bit PCA9555 / TCA9555 support). The TCA9555 is register-compatible with the PCA9555. Add this to the example:

```
#include <Wire.h>
#include <SparkFun_I2C_Expander_Arduino_Library.h> // http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

const int I2C_SDA = 8;              // Main I2C bus (TCA9555)
const int I2C_SCL = 9;
const uint8_t TCA9555_ADDRESS = 0x20;
const uint8_t EXP_RB_PWR_ON_IN = 9; // P1_1
const uint8_t EXP_RB_RESET = 10;    // P1_2
const uint8_t EXP_RB_ISO = 14;      // P1_6

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555

// Configure a TCA9555 pin as an output and drive it low, without a high glitch
void expanderOutputLow(uint8_t pin)
{
  io.digitalWrite(pin, LOW); // Set the level before making the pin an output
  io.pinMode(pin, OUTPUT);
  io.digitalWrite(pin, LOW);
}

// Library callbacks: driving the TCA9555 pin high pulls the 9604 pin low. So invert state
void powerOnPinWrite(bool state) { io.digitalWrite(EXP_RB_PWR_ON_IN, state ? LOW : HIGH); }
void resetPinWrite(bool state) { io.digitalWrite(EXP_RB_RESET, state ? LOW : HIGH); }

// Connect the RockBLOCK signals and give the library the PWR_ON and RESET callbacks.
// Call this after Serial1.begin (see UART Pins) and before myModule.begin
bool connectRockBLOCK()
{
  Wire.begin(I2C_SDA, I2C_SCL);
  if (io.begin(TCA9555_ADDRESS, Wire) == false)
    return false;
  expanderOutputLow(EXP_RB_PWR_ON_IN); // Do not toggle the 9604 power
  expanderOutputLow(EXP_RB_RESET);     // Do not reset the 9604
  expanderOutputLow(EXP_RB_ISO);       // Connect the RockBLOCK signals to the ESP32-S3
  myModule.setPowerOnPinWriteCallback(&powerOnPinWrite);
  myModule.setResetPinWriteCallback(&resetPinWrite);
  return true;
}
```

In `setup()`, after the "Press any key to begin" wait:

```
  // Start Serial1 on the Shield pins, with the RX pull-up - see UART Pins

  if (connectRockBLOCK() == false)
  {
    Serial.println(F("TCA9555 not detected. Freezing..."));
    while (1)
      ;
  }

  // Initialize the Iridium 9604
  if (myModule.begin(moduleSerial, 115200) )
  ...
```

### ESP-IDF

This uses the Espressif [esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) component. Add it to the example's `main/idf_component.yml`:

```
dependencies:
  ...
  espressif/esp_io_expander_tca95xx_16bit: "^2.0.2"
```

Add this to the example's `main.cpp`:

```
#include "driver/i2c_master.h"
#include "esp_io_expander_tca95xx_16bit.h"

#define PIN_I2C_SDA GPIO_NUM_8 // Main I2C bus (TCA9555)
#define PIN_I2C_SCL GPIO_NUM_9
#define TCA9555_ADDRESS 0x20
#define EXP_RB_PWR_ON_IN IO_EXPANDER_PIN_NUM_9 // P1_1
#define EXP_RB_RESET IO_EXPANDER_PIN_NUM_10    // P1_2
#define EXP_RB_ISO IO_EXPANDER_PIN_NUM_14      // P1_6

static i2c_master_bus_handle_t i2cBus = NULL;     // The main I2C bus
static esp_io_expander_handle_t expander = NULL; // The TCA9555

// Configure TCA9555 pins as outputs, driven low, without a high glitch.
// The component sets its copy of the output register to 0xFFFF when it is created, and esp_io_expander_set_level()
// only changes pins which are already outputs. Making the pins outputs first would drive them high briefly.
// So write the output register directly while the pins are still inputs, then make them outputs
static void expanderOutputsLow(uint32_t pins)
{
    uint32_t output = 0;
    ESP_ERROR_CHECK(expander->read_output_reg(expander, &output));
    ESP_ERROR_CHECK(expander->write_output_reg(expander, output & ~pins));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, pins, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, pins, 0));
}

// Library callbacks: driving the TCA9555 pin high pulls the 9604 pin low. So invert state
static void powerOnPinWrite(bool state) { esp_io_expander_set_level(expander, EXP_RB_PWR_ON_IN, state ? 0 : 1); }
static void resetPinWrite(bool state) { esp_io_expander_set_level(expander, EXP_RB_RESET, state ? 0 : 1); }

// Create the main I2C bus, connect the RockBLOCK signals and give the library the PWR_ON and RESET callbacks.
// Freezes if the TCA9555 is not detected
static void connectRockBLOCK(void)
{
    i2c_master_bus_config_t busConfig = {};
    busConfig.i2c_port = I2C_NUM_0;
    busConfig.sda_io_num = PIN_I2C_SDA;
    busConfig.scl_io_num = PIN_I2C_SCL;
    busConfig.clk_source = I2C_CLK_SRC_DEFAULT;
    busConfig.glitch_ignore_cnt = 7;
    busConfig.flags.enable_internal_pullup = true; // The Shield has 2.2k pull-ups too (JP5)
    ESP_ERROR_CHECK(i2c_new_master_bus(&busConfig, &i2cBus));

    if (i2c_master_probe(i2cBus, TCA9555_ADDRESS, 100) != ESP_OK)
        freeze("TCA9555 not detected. Freezing...");
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2cBus, TCA9555_ADDRESS, &expander)); // All pins inputs
    expanderOutputsLow(EXP_RB_PWR_ON_IN | EXP_RB_RESET); // Do not toggle the 9604 power, do not reset the 9604
    expanderOutputsLow(EXP_RB_ISO);                      // Connect the RockBLOCK signals to the ESP32-S3

    myModule.setPowerOnPinWriteCallback(&powerOnPinWrite);
    myModule.setResetPinWriteCallback(&resetPinWrite);
}
```

In `app_main()`, call `connectRockBLOCK()` immediately before `beginModule(myModule)`.

Note: `beginModule()` starts the UART (`initModuleUart()`) and then calls `begin()`, so in the ESP-IDF examples the TX pin is undriven for a few milliseconds after RB_ISO goes low. That is not a problem for the examples. If your own code waits between connecting the RockBLOCK and calling `begin()`, start the UART first - as the Shield's Example20 does.

## UART Pins

The 9604 UART is connected to ESP32-S3 UART1 ("Serial1") pins:

| ESP32-S3 | Signal | RockBLOCK |
| --- | --- | --- |
| GPIO17 | TXD1 | TXDI (J4 pin 10), via bus switch U2 |
| GPIO18 | RXD1 | RXDO (J4 pin 12), via bus switch U16 |

(GPIO16 carries the RockBLOCK TXDO_GNSS output, via U9. The library does not use it: the 9604 GNSS NMEA messages arrive on the main UART as `+UUGNMEA` URCs. Hardware flow control - RTS / CTS - is not connected.)

**The RX pull-up:** the bus switches only pass a high level of about 2.3 - 2.5V, which is close to the ESP32-S3 input-high threshold. Enable the ESP32-S3 internal pull-up on GPIO18 so RXD1 reaches a full 3.3V.

### Arduino

On the ESP32-S3, `Serial1` defaults to other pins. The library examples contain these (commented-out) lines:

```
  // On ESP32, if you need non-default serial pins, uncomment and adapt the next three lines:
  //int rxPin = 16;
  //int txPin = 17;
  //moduleSerial.begin(115200, SERIAL_8N1, rxPin, txPin);
```

Replace them with:

```
#include "driver/gpio.h" // gpio_pullup_en() - add this at the top of the example
...
  // Start Serial1 on the Shield pins: RX GPIO18, TX GPIO17
  int rxPin = 18;
  int txPin = 17;
  moduleSerial.begin(115200, SERIAL_8N1, rxPin, txPin);
  // The bus switch only passes a high level of about 2.3 - 2.5V: the internal pull-up takes RXD1 to a full 3.3V
  gpio_pullup_en((gpio_num_t)rxPin);
```

Do this before `connectRockBLOCK()` and `myModule.begin(moduleSerial, 115200)`. The library preserves your pin selection when `begin()` sets the baud rate.

### ESP-IDF

In menuconfig ("Example Configuration"):

* UART port number: 1
* UART TX GPIO: **17**
* UART RX GPIO: **18** (the default, 16, is the RockBLOCK TXDO_GNSS output)
* UART RTS GPIO and UART CTS GPIO: -1
* PWR_ON GPIO: -1

Add the RX pull-up to `initModuleUart()` (in the "Example helpers" at the top of `main.cpp`), after `uart_set_pin()`:

```
    // The bus switch only passes a high level of about 2.3 - 2.5V: the internal pull-up takes RXD1 to a full 3.3V
    gpio_pullup_en((gpio_num_t)CONFIG_EXAMPLE_UART_RX_GPIO);
```

## LTE-M Registration

The LTE-M examples check that the 9604 is registered on the network with `getOperator()`, and stop ("The Iridium 9604 is not yet connected to an operator...") if it is not. They assume the 9604 has been on for a while. On the Shield, the 9604 has usually only just been turned on - after the supercapacitors have charged - and it can take from a few seconds to a few minutes to register. If you see that message, wait a minute and reset the ESP32-S3 (or rerun the example). Or replace the `getOperator()` check with a loop which waits for the 9604 to register. (The RockBLOCK needs a SIM card with a data plan, and an LTE antenna.)

### Arduino

```
  // Wait (up to 3 minutes) for the 9604 to register on the network
  String currentOperator = "";
  unsigned long registrationStart = millis();
  while (myModule.getOperator(&currentOperator) != IRIDIUM_9604_SUCCESS)
  {
    if (millis() - registrationStart > 180000)
    {
      Serial.println(F("The Iridium 9604 did not connect to an operator. Freezing..."));
      while (1)
        delay(1000);
    }
    Serial.println(F("Not yet connected to an operator. Waiting..."));
    delay(5000);
  }
  Serial.print(F("Connected to: "));
  Serial.println(currentOperator);
```

### ESP-IDF

```
    // Wait (up to 3 minutes) for the 9604 to register on the network
    std::string currentOperator = "";
    unsigned long registrationStart = millis();
    while (myModule.getOperator(&currentOperator) != IRIDIUM_9604_SUCCESS)
    {
        if (millis() - registrationStart > 180000)
            freeze("The Iridium 9604 did not connect to an operator. Freezing...");
        printf("Not yet connected to an operator. Waiting...\n");
        delay(5000);
    }
    printf("Connected to: %s\n", currentOperator.c_str());
```

(`millis()`, `delay()` and `freeze()` are in the "Example helpers" at the top of the ESP-IDF examples' `main.cpp`.)

The 9604 does not support the SARA-R5 `AT+UPSD` / `AT+UPSDA` data profiles. The examples which use sockets check that the PDP context used by the 9604 internal TCP/IP stack (`AT+UDCONF=19`, normally cid 1) is active, and activate it if needed. No change is needed for the Shield.

## Console Input

The Arduino examples which ask you to type something (a server name, a phone number, a message) wait for a **Carriage Return** at the end of the line. Set the Arduino IDE Serial Monitor line ending to **Carriage return** (or **Both NL & CR**). With the default (**New Line**), nothing happens when you press Enter.

The ESP-IDF examples read the console with `consoleRead()` / `consoleReadLine()`. On the Shield, `consoleRead()` must be replaced - see [ESP32-S3 Target](#esp32-s3-target).

## Qwiic I2C Bus

Examples 15 and 16 (GNSS_NTRIP_Caster) need an external u-blox RTK GNSS (e.g. ZED-F9P or ZED-X20P) connected to one of the Shield's Qwiic connectors (J7 or J11). (The 9604's internal u-blox M10 GNSS cannot use RTK corrections.)

* The Qwiic bus is connected to the Shield's main I2C bus - **SDA GPIO8, SCL GPIO9** - through a PCA9306 isolator (U15). The TCA9555 is on the same bus
* The Qwiic connectors are powered from the switched peripheral rail (3.3V_P). The rail and the PCA9306 are enabled by **VP_EN (GPIO4)**, which has a 10k pull-down: **the Qwiic connectors are off by default**. Drive VP_EN high before starting the GNSS, and give the GNSS time to start
* VP_EN also powers the microSD socket, the e-Paper display, the external SPI connector (J13) and the buzzer

### Arduino

The examples call `Wire.begin()` and then `myGNSS.begin()` (which uses `Wire`). `Wire` has already been started on GPIO8 / GPIO9 by `connectRockBLOCK()` (see [UART Signal Isolation](#uart-signal-isolation)), so replace `Wire.begin();` with:

```
  // Enable the peripheral power (3.3V_P) and the Qwiic I2C isolator
  const int VP_EN = 4;
  digitalWrite(VP_EN, HIGH); // Set the level before making the pin an output
  pinMode(VP_EN, OUTPUT);
  digitalWrite(VP_EN, HIGH);
  delay(1000); // Give the GNSS time to start
```

### ESP-IDF

The examples' `beginGNSS()` creates its own I2C bus on `I2C_NUM_0`, using the menuconfig "I2C SDA GPIO (GNSS)" and "I2C SCL GPIO (GNSS)" pins. Their defaults (21 and 22) are wrong for the Shield: the ESP32-S3 has no GPIO22, and GPIO21 is RB_~CHG_EN. And the main I2C bus already exists: `connectRockBLOCK()` created it on `I2C_NUM_0`, GPIO8 / GPIO9, for the TCA9555. So change `beginGNSS()` to use that bus:

```
// Enable the Qwiic power and begin the GNSS on the main I2C bus. Freezes if the GNSS is not detected
static void beginGNSS(void)
{
    // Enable the peripheral power (3.3V_P) and the Qwiic I2C isolator: VP_EN (GPIO4) high
    gpio_reset_pin(GPIO_NUM_4);
    gpio_set_level(GPIO_NUM_4, 1); // Set the level before making the pin an output
    gpio_set_direction(GPIO_NUM_4, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_NUM_4, 1);
    delay(1000); // Give the GNSS time to start

    // myGNSS.enableDebugging(); // Uncomment this line to enable helpful GNSS debug messages on the console

    if (myGNSS.begin(i2cBus) == false) // i2cBus was created by connectRockBLOCK()
        freeze("u-blox GPS not detected at default I2C address. Please check wiring. Freezing.");
    printf("u-blox module connected\n");
}
```

The menuconfig I2C GPIO settings are then not used.

## Using the e-Paper Display

The library examples do not use the e-Paper display. If you add it (see Example03_e-Paper and `EPaperText.h`):

* The display is also powered by VP_EN (3.3V_P), and shares the SPI bus with the microSD socket and the external SPI connector: drive all of their chip selects (GPIO1, GPIO2, GPIO10, GPIO15) high before you start the display
* An e-Paper update blocks the main loop for a while, even a partial update. Data from the 9604 - e.g. RTCM correction data at around 1kB per second - keeps arriving while it does. Make the 9604 UART receive buffer large enough to hold it: **4096 bytes**. With Arduino, call `Serial1.setRxBufferSize(4096)` **before** `Serial1.begin()`. (The default is 256 bytes.) The ESP-IDF examples already install the UART driver with a 4096 byte receive buffer
* Update the display from the main loop, not from inside a library callback: let the callback copy the data and set a flag
