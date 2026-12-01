# Example22_9604_Ping (ESP-IDF)

## What it tests

This example tests the **RockBLOCK 9604 LTE-M (Cat M1)** data connection. The Shield must be mounted on the RockBLOCK 9604.

It is `Example8_Ping` from the [SparkFun Iridium 9604 Library](https://github.com/sparkfun/SparkFun_Iridium_9604_Library), adapted for the Shield. You enter the name (or IP address) of a server on the console. The 9604 pings it four times (`AT+UPING`) and the library calls a callback for each `+UUPING` result URC.

## Starting the 9604

The 9604 is connected and started exactly as in [Example20_9604_NMEA_RMC](../Example20_9604_NMEA_RMC) - see its README for the details:

1. RB_~CHG_EN (GPIO21) is driven **high** (charger off) and the 9604 UART (`UART_NUM_1`) is installed on GPIO17 (TX) / GPIO18 (RX) with a 4096 byte receive buffer, and the internal pull-up on RXD1.
2. VP_EN is driven high (peripheral power), and the e-Paper display is cleared with a full update. All later updates are partial.
3. The TCA9555 is configured without glitches: RGB LED, buzzer, RB_PWR_ON_IN and RB_RESET low, then RB_ISO **low** to connect the RockBLOCK signals.
4. RB_~CHG_EN is driven **low** to enable the supercapacitor charger, and the PWR_ON / RESET pin write callbacks are passed to the library.
5. "Waiting 10 secs" (supercapacitors charging), "Power on 9604" (`modulePowerOn()`, then 5 seconds), "Begin 9604 comms", then `begin()` is retried until the 9604 responds.

Then, for the LTE-M data connection:

6. `setRAT(IRIDIUM_9604_RAT_LTE_CAT_M1)` selects LTE Cat M1. It does nothing if LTE Cat M1 is already selected.
7. "Waiting for LTE": the 9604 has only just been turned on, so the example calls `getOperator()` every 5 seconds - for up to 3 minutes - until the 9604 has registered on the network. The operator name is shown on the e-Paper display. (The library examples assume the 9604 is already registered, and stop if it is not.)
8. The PDP context used by the 9604 internal TCP/IP stack (`AT+UDCONF=19`, normally cid 1) is checked with `getDefaultPDPcontext()` and `getPDPcontextState()`, and activated with `activatePDPcontext()` if needed. The 9604 does not support the SARA-R5 `AT+UPSD` / `AT+UPSDA` data profiles.

The RockBLOCK must have a SIM card with a data plan, and an LTE antenna.

## What it does

After the start-up above, the example shows "Enter server name" on the e-Paper display and asks for the server name on the console. The console input is read directly from the USB Serial/JTAG receive FIFO (`usb_serial_jtag_ll_read_rxfifo()`), as in Example06_Serial1Loopback. Each character you type is echoed, and Backspace works. Press Enter to ping the server.

The 9604 sends four 32-byte pings (the library defaults: 5 second timeout, TTL 32). Each result is printed on the console, and on the e-Paper display:

```
server name
IP address
RTT 123 ms
TTL 52
```

The server name is cut to 18 characters if it is longer. RTT is the Round Trip Time; TTL is the Time To Live (hops) of the reply.

## What you should see

```
SparkFun RockBLOCK 9604 Shield - Example22_9604_Ping
...
Iridium 9604 connected!
Waiting for LTE
Not yet connected to an operator. Waiting...
...
Connected to: <operator>

Enter the name of the server you want to ping (followed by Enter):
www.google.com
Pinging www.google.com

Ping Result:  Retry #:1  Ping Size (Bytes):32  Remote Host:"www.google.com"  IP Address:"192.0.2.1"  Time To Live (hops):115  Round Trip (ms):312
www.google.com
192.0.2.1
RTT 312 ms
TTL 115
...
```

(The numbers above are only an illustration.)

## How it works

`myModule.ping(server)` sends `AT+UPING`. The results arrive later as `+UUPING` URCs: `bufferedPoll()` processes them and calls the callback set with `setPingCallback()`. The callback only queues the result; the main loop prints it and updates the display - because the e-Paper update blocks for a while. The 9604 sends the four results about one second apart, and an e-Paper update takes longer than that, so several results can arrive in a single `bufferedPoll()`. The queue (8 results) makes sure none are lost: the main loop shows them one at a time. With ESP-IDF, the callback is `void process_ping_result(int retry, int p_size, std::string remote_hostname, SfeIPAddress ip, int ttl, long rtt)`. `SfeIPAddress` is inside namespace `SparkFun_Iridium_9604`, so the example has `using namespace SparkFun_Iridium_9604;`.

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper (10x20 font, four lines of 18 characters). Auto-update is turned off, so the four lines are sent to the display with a single partial `update()`.

Uses the [sparkfun/sparkfun_iridium_9604_library](https://components.espressif.com/components/sparkfun/sparkfun_iridium_9604_library), [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) components.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
