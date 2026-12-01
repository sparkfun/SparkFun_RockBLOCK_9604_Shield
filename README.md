# SparkFun RockBLOCK 9604 Shield

![SparkFun RockBLOCK 9604 Shield](./docs/SparkFun_RockBLOCK_9604_Shield.png)

A multi-purpose shield for your RockBLOCK 9604, featuring:

- Low power design with a dedicated STM32G030 power supervisor
- Wake on motion - from IMU interrupt
- Wake on sound - from MEMS mic - loud sounds only!
- Sleep on power fail - from voltage supervisor
- ESP32-S3 - providing WiFi and BLE connectivity
- SMA antenna connection via u.FL jumper
- e-Paper display
- Beeper
- 5-switch keypad
- Pressure, Humidity and Temperature sensor
- microSD storage
- RGB LED
- Qwiic connectors x 2 with bus isolation
- JST connectors: UART, SPI, I/O
- Solderless pass-through header for easy connection to the RockBLOCK 9604
- Power options: USB-C (5V) and 2.1/5.5mm barrel jack (7V-30VDC)
- Sleep current:
    - Sleep-For-Duration: 20uA Typical (Barrel Jack at 30V)
    - Sleep-For-Duration: 100uA Typical (USB-C at 5V)
    - Wake-On-Motion: 45uA Typical (Barrel Jack at 30V)
    - Wake-On-Motion: 126uA Typical (USB-C at 5V)
    - Wake-On-Sound: 407uA Typical (Barrel Jack at 30V)
    - Wake-On-Sound: 487uA Typical (USB-C at 5V)

## Repository Contents

* [**/Hardware**](./Hardware/) - KiCad design files, schematic, etc..
    * [**Schematic**](./Hardware/SparkFun_RockBLOCK_9604_Shield.pdf) - pdf schematic with datasheet links etc.
    * [**Dimensions**](./Hardware/SparkFun_RockBLOCK_9604_Shield_Dimensions.png) - PCB dimensions in png format
* [**/examples**](./examples) - examples demonstrating how to use the Shield. Written for and tested with the Arduino IDE
* [**/idf_examples**](./idf_examples) - examples demonstrating how to use the Shield. Written for and tested with the Espressif IDF
* [**/docs**](./docs/) - documentation.
    * [**Connectivity diagram**](./docs/SparkFun_RockBLOCK_9604_Shield_Connectivity_Diagram.png) - easy-to-read connectivity block diagram
    * [**Power diagram**](./docs/SparkFun_RockBLOCK_9604_Shield_Power_Block_Diagram.png) - easy-to-read power block diagram
    * [**Design notes**](./docs/Design_Notes.md) - notes explaining why we designed the Shield the way we did
    * [**Adapting the Iridium 9604 Library examples**](./docs/Iridium_9604_Library.md) - notes explaining how to adapt the SparkFun Iridium 9604 Library examples to run on the RockBLOCK 9604 Shield

## License Information

This design is _**open source**_!

Please see [LICENSE.md](./LICENSE.md) for full details.

- Your friends at SparkFun.
