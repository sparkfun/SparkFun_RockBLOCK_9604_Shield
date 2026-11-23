# Example06_Serial1Loopback (ESP-IDF)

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

The IDF equivalent of `Serial` is the console: the USB Serial/JTAG port on the USB-C connector. Incoming characters are read straight from its receive FIFO with `usb_serial_jtag_ll_read_rxfifo()`, which returns immediately if nothing has been typed. Outgoing characters are written to stdout. The equivalent of `Serial1` is **UART1**, routed to GPIO43 (TXD0) and GPIO44 (RXD0) through the GPIO matrix, at 115200 baud, 8N1.

Why the USB port is read this way: installing the USB Serial/JTAG driver (`usb_serial_jtag_driver_install()`) caused an interrupt watchdog reset (rolling reboots) on ESP-IDF v6.1, and without the driver a non-blocking `read()` on stdin never returns any data. Reading the receive FIFO directly needs neither the driver nor an interrupt.

Line endings: the monitor sends CR (or CR LF) when you press Enter. These go through the loopback unchanged, and when they come back, CR or CR LF is shown as a single new line.

Needs ESP-IDF v5.2 or later. Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`. The monitor sends each character as you type it.
