/*
  SparkFun RockBLOCK 9604 Shield - Example06_Serial1Loopback (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests the Serial1 (TXD0 and RXD0) signals at the 4-way JST connector.
  Plug a 4-way JST cable into the connector; connect RX to TX; upload the example and open the
  Serial Monitor / Console. Anything you type should be echoed straight back in this loopback test.

  How it works:
    * In the Arduino example, "Serial" is the native USB port and "Serial1" is the UART on the JST connector.
      Here:
        * "Serial" is the console: the USB Serial/JTAG port on the USB-C connector
            * Incoming characters are read directly from the USB Serial/JTAG receive FIFO with
              usb_serial_jtag_ll_read_rxfifo(). This returns straight away if nothing has been typed
            * Outgoing characters are written to stdout, then fsync() sends them to the PC straight away.
              (Without the driver, the console only sends its transmit FIFO after a new line)
        * "Serial1" is UART1, connected to the TXD0 and RXD0 pins through the GPIO matrix
    * Every character received from the console is sent to UART1, unchanged
    * Every character received from UART1 is sent to the console
    * With RX connected to TX at the JST connector, each character goes out on TXD0, comes straight
      back in on RXD0, and is sent back to the console
    * If nothing is echoed: check the RX-TX link. With the link removed, nothing should be echoed

  Why the USB Serial/JTAG port is read this way:
    * Installing the USB Serial/JTAG driver (usb_serial_jtag_driver_install) caused an interrupt
      watchdog reset on ESP-IDF v6.1
    * Without the driver, a non-blocking read() on stdin never returns any data
    * Reading the receive FIFO directly needs neither the driver nor an interrupt

  Line endings: the monitor sends CR (or CR LF) when you press Enter. These are sent through the loopback
  unchanged. When they come back, CR or CR LF is shown as a single new line.

  Connections:
    * TXD0 : ESP32-S3 GPIO43 - 4-way JST connector (J12) pin 2
    * RXD0 : ESP32-S3 GPIO44 - 4-way JST connector (J12) pin 3
    * GND  : 4-way JST connector (J12) pin 4

  Open the console with: idf.py monitor
  (The monitor sends each character as you type it.)

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/uart.h"
#include "hal/usb_serial_jtag_ll.h"
#include "esp_log.h"

static const char *TAG = "Example06_Serial1Loopback";

// ESP32-S3 GPIO connections
#define PIN_SERIAL1_TX 43 // TXD0 - 4-way JST connector pin 2
#define PIN_SERIAL1_RX 44 // RXD0 - 4-way JST connector pin 3

#define SERIAL1_UART UART_NUM_1 // "Serial1"
#define SERIAL1_BAUD 115200

#define BUF_SIZE 256
#define USB_FIFO_SIZE 64             // The USB Serial/JTAG receive FIFO holds up to 64 bytes
#define POLL_TICKS pdMS_TO_TICKS(10) // How long each UART read waits for data. This also lets other tasks run

// Send characters received from "Serial1" to the console.
// CR, or CR followed by LF, is shown as one new line. (The console turns '\n' into CR LF)
static void console_write(const uint8_t *buf, int len)
{
    static bool last_was_cr = false;
    for (int i = 0; i < len; i++)
    {
        uint8_t c = buf[i];
        if (c == '\r')
        {
            putchar('\n');
            last_was_cr = true;
            continue;
        }
        if ((c == '\n') && last_was_cr)
        {
            last_was_cr = false; // Already started the new line
            continue;
        }
        last_was_cr = false;
        putchar(c);
    }
    fflush(stdout);              // Send the characters from the stdout buffer to the console
    fsync(fileno(stdout));       // Push them out of the USB Serial/JTAG transmit FIFO now. Without the driver, the
                                 // console only does this after a '\n', so characters would not appear until Enter
}

void app_main(void)
{
    // "Serial1": UART1 on the TXD0 and RXD0 pins
    const uart_config_t uart_cfg = {
        .baud_rate = SERIAL1_BAUD,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_ERROR_CHECK(uart_driver_install(SERIAL1_UART, BUF_SIZE * 2, 0, 0, NULL, 0)); // RX buffer, no TX buffer (writes block until sent)
    ESP_ERROR_CHECK(uart_param_config(SERIAL1_UART, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(SERIAL1_UART, PIN_SERIAL1_TX, PIN_SERIAL1_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    vTaskDelay(pdMS_TO_TICKS(1000));
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example06_Serial1Loopback");
    ESP_LOGI(TAG, "Connect RX to TX at the 4-way JST connector. Anything you type should be echoed back");

    uint8_t buf[BUF_SIZE];

    while (1)
    {
        // "Serial" (console) -> "Serial1" (TXD0)
        // Read whatever is waiting in the USB Serial/JTAG receive FIFO. Returns 0 if nothing has been typed
        uint32_t usb_len = usb_serial_jtag_ll_read_rxfifo(buf, USB_FIFO_SIZE);
        if (usb_len > 0)
            uart_write_bytes(SERIAL1_UART, buf, usb_len);

        // "Serial1" (RXD0) -> "Serial" (console)
        int len = uart_read_bytes(SERIAL1_UART, buf, sizeof(buf), POLL_TICKS);
        if (len > 0)
            console_write(buf, len);
    }
}
