# Example06_Serial1Loopback

## What it tests

This example tests the Serial1 (TXD0 and RXD0) signals at the 4-way JST connector. Plug a 4-way JST cable into the connector; connect RX to TX; upload the example and open the Serial Monitor / Console. Anything you type should be echoed straight back in this loopback test.

| Signal | ESP32-S3 GPIO | 4-way JST connector (J12) |
| :--- | :---: | :---: |
| TXD0 | 43 | pin 2 |
| RXD0 | 44 | pin 3 |
| GND | - | pin 4 |

## How it works

Every character received from the USB port is sent out on TXD0, and every character received on RXD0 is sent back to the USB port. With RX connected to TX, each character you type goes out on TXD0, comes straight back in on RXD0, and appears in the monitor. Remove the RX-TX link and nothing should be echoed, which confirms the echo is coming through the connector.

No peripheral power is needed: TXD0 and RXD0 go straight from the ESP32-S3 to the connector, with ESD protection on the always-on 3.3V_A rail.

In Arduino terms, `Serial` is the native USB port and `Serial1` is the UART on the JST connector. `Serial1` is started on GPIO43 / GPIO44 with `Serial1.begin(115200, SERIAL_8N1, 44, 43)`, because on the ESP32-S3 it defaults to other pins.

**USB CDC On Boot** must be **Enabled** in the Arduino IDE Tools menu, so that `Serial` is the USB-C port. Open the Serial Monitor at 115200 baud.
