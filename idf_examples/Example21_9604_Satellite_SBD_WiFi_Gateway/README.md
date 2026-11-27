# Example21_9604_Satellite_SBD_WiFi_Gateway (ESP-IDF)

## What it tests

This example is a comprehensive test of the Shield's capabilities, including the **ESP32-S3 WiFi** and **9604 SBD satellite communication**. The Shield must be mounted on the RockBLOCK 9604.

The ESP32-S3 creates a WiFi Access Point. Connect a phone, tablet or computer to it, and a **captive portal** web page opens. On the page you can type a message and send it as an Iridium Short Burst Data (SBD) message, check for messages, and read the most recent message received. The page also shows the time, date and position from the 9604's GNSS.

**Sending and receiving SBD messages uses Iridium credits.** Every "Send" and every "Check for messages" is an SBD session.

## What it does

1. Starts the 9604 exactly as [Example20_9604_NMEA_RMC](../Example20_9604_NMEA_RMC) does: RB_~CHG_EN, the early UART, the TCA9555, the PWR_ON / RESET callbacks, the 10 second charging wait, `modulePowerOn()`, then `begin()` until the 9604 responds.
2. Selects the satellite RAT (`setRAT(IRIDIUM_9604_RAT_SATELLITE)`), turns the GNSS on and enables the NMEA RMC message, with a callback. The RMC data goes to the web page; it is not printed.
3. Reads the 9604's satellite serial number and IMEI (`getSatelliteSerialNumber`). It **keeps retrying** until they have been read: the Access Point is never started with a default SSID or password.
4. Reads the WiFi password from the ESP32-S3 Non-Volatile Storage (NVS). If there is no password yet - or the Nav Switch **CENTER** button is held down - it generates a new random password and stores it (see [The WiFi password](#the-wifi-password)).
5. Starts the WiFi Access Point: SSID **`RB9604_`** followed by the serial number, **WPA2 / WPA3**, up to four stations.
6. Shows the SSID and password on the e-Paper display, then puts the display into deep sleep:

```
SSID:
RB9604_012345
Password:
ABCD2EFGH3JKLM4N
```

(The SSID and password above are only an illustration.)

7. Starts a DNS server (every name points to the Shield, 192.168.4.1) and a web server. Phones and computers check for internet access when they join a WiFi network; those checks are redirected to the portal page, so it opens automatically. If it does not, browse to **http://192.168.4.1/**. A computer which also has a wired (Ethernet) connection usually does not open the page automatically: it looks up the check address through the wired connection, reaches the real internet check server and ends up on that server's page (e.g. msn.com on Windows). On those computers, browse to **http://192.168.4.1/** (or bookmark it).
8. Talks to the web page over a WebSocket, and runs the SBD sessions in the background (`setSBDCallback`), so the page keeps updating during a session.

## Using the web page

* **NMEA RMC**: the time, date, latitude and longitude from the latest NMEA RMC message. "--:--:--", "----/--/--" and "Not Available" are shown until the GNSS has the time, date and a fix. The 9604's NMEA messages are turned off during each SBD session (so they can not interfere with it), and turned back on when it is complete: the position does not update during a session.
* **STATUS**: "SBD started", then the result of the session (the box grows to show all of it), e.g. `Success - MO status 0 (...), MOMSN 12, MT status 1, MT length 34, MT queued 0`. If the session fails, the library error code is shown too, e.g. `Failed (error 9) - MO status 18 (Connection lost (RF drop)), ...`.
* **Send Message**: type (or paste) a message of up to 340 characters. Only printable ASCII characters, plus new lines, can be sent: other characters are removed, with a warning. **Paste Location** inserts the position at the cursor, as `DD.DDDDDDDN,DDD.DDDDDDDE`. **Send** starts an SBD session which sends the message and receives any waiting message. An empty message is a mailbox check. A message made only of pairs of HEX digits (`0`-`9`, `A`-`F`, upper case - nothing else) is sent as **binary**: e.g. `48656C6C6F` is sent as the five bytes 0x48 0x65 0x6C 0x6C 0x6F. A binary message can be up to 680 HEX digits: the full 340 bytes. The page shows "Binary: N / 340 bytes" next to the character count when it will be sent as binary. A text message longer than 340 characters can not be sent: the page shows a warning, and **Send** is greyed out. Paste Location always pastes plain text. The box is sized (to the width of the screen) to show a full 680-digit message without scrolling.
* **Receive Message**: "Waiting messages" is the number of messages waiting at the gateway, after the most recent session ("Unknown" before the first). The box shows the most recent received message: as text if it contains only printable ASCII characters (plus CR, LF and TAB), otherwise as ASCII-encoded hex (two characters per byte, no separators). The box is sized to show a full 270-byte message as hex (540 characters) without scrolling. **Check for messages** starts an SBD session which sends nothing.
* While an SBD session is in progress, **Send** and **Check for messages** are greyed out on every page. A session can take several minutes (the library times out after 5 minutes).

### Who can click the buttons?

The 'write' privileges belong to a **web page connection**, not to a person or a device:

* The first page to connect has the 'write' privileges: the badge says **You can send**.
* Every other page is **Read only** - including a second page or browser tab on the same phone. Read only pages see everything, but their buttons are always greyed out.
* When the 'write' page closes, the ESP32-S3 tells the other open pages. Each read only page reconnects after a short random delay (0.2 to 2 seconds): the **first new connection** gets the 'write' privileges, and the other pages stay read only. A page opened at that moment can get them too. This matters for captive portals: phones and computers often open a hidden or automatic page first, which takes the 'write' privileges and then closes.
* On a phone, the captive portal window and a browser tab are two pages.
* Up to four stations can join the Access Point, and up to eight pages can be connected at once.

## The WiFi password

The password is unique to each Shield and random:

* On first use, the example reads 32 random bytes from the ESP32-S3 **hardware random number generator** (`esp_fill_random`). Its output is only truly random while an entropy source is running, so the internal noise source is enabled (`bootloader_random_enable()`) - WiFi has not started yet.
* The IMEI is **mixed in**: the password is made from SHA-256(random bytes + IMEI). The IMEI is not used as a seed - it is printed on the RockBLOCK label and sent to the Iridium gateway with every message, so a password derived only from it could be guessed. The random bytes provide the randomness.
* The hash is turned into **16 characters** from the alphabet `ABCDEFGHJKLMNPQRSTUVWXYZ23456789` (no look-alike characters such as 0 / O and 1 / I / L): 80 bits.
* It is stored in NVS, so it stays the same after a reset or power cycle. It is shown only on the e-Paper display - **never** printed to the console.
* **Factory reset**: hold the Nav Switch **CENTER** button down while the example starts (press RESET, and keep CENTER held until "Waiting 10 secs" appears on the display). A new password is generated and stored. Devices which remember the old password will need the new one.

## Security

This example follows the essential cybersecurity requirements of the EU **Cyber Resilience Act** (CRA, Regulation (EU) 2024/2847, Annex I Part I), as far as an example can. (The cybersecurity requirements of the Radio Equipment Directive - Delegated Regulation (EU) 2022/30 - have been repealed by Delegated Regulation (EU) 2026/339, in favour of the CRA. The CRA Annex I requirements apply from 11 December 2027.)

| CRA Annex I, Part I | How this example addresses it |
| :--- | :--- |
| Secure by default configuration, including the possibility to reset to the original state | A unique, random 80-bit WiFi password (no default password). WPA2 / WPA3 (no open network). No fall back to a default SSID or password if the serial number can not be read. Factory reset: Nav Switch CENTER held at start-up |
| Protection from unauthorised access | WPA2-PSK / WPA3-SAE, with Protected Management Frames available. Only one web page connection has the 'write' privileges; it is given a random 128-bit session token, which every command must carry (compared in constant time). The ESP32-S3 enforces this itself: commands from read only pages, or with a wrong token, are rejected |
| Confidentiality of data | The WiFi link is encrypted (WPA2 / WPA3). The password is never printed to the console. Received messages are held only in RAM |
| Integrity of data and commands | Every command is checked on the ESP32-S3: a strict JSON reader (one flat object, ASCII only), message length (340 characters of text, or 680 HEX digits - 340 bytes - of binary) and characters (printable ASCII, CR, LF), WebSocket message size (1024 bytes). Only one SBD session at a time |
| Data minimisation | Only the data needed is handled: no logging of the messages, and the stations' MAC addresses are not logged |
| Availability; resilience against denial of service | Up to four stations and eight page connections. Commands are queued (one at a time) and carried out by the main loop. The web server, DNS server and 9604 work independently of each other |
| Limit attack surfaces, including external interfaces | Access Point only: no station mode, no routing, no connection to the internet. Only the DNS server (port 53) and the web server (port 80) run. The web page files are embedded in the firmware: nothing is loaded from the internet. A Content-Security-Policy only allows the page's own files and its WebSocket; `X-Content-Type-Options: nosniff`; no referrer |
| Security updates | Not covered by this example. A product would need a secure update mechanism (e.g. signed OTA updates) |

**Limits** - please read these:

* The web page is served over **plain HTTP**, not HTTPS. Captive portals can not use HTTPS with a self-signed certificate (the browser warns, and the portal does not open). The traffic is protected by the WPA2 / WPA3 link encryption: anyone who knows the WiFi password can see it.
* Anyone who can see the e-Paper display can read the password.
* An example can not make a product CRA compliant by itself. Compliance depends on the manufacturer's cybersecurity risk assessment and the whole product - including vulnerability handling (Annex I, Part II) and security updates.

## Notes

* **Power**: an SBD transmission draws about 1.4 W in short peaks, which the RockBLOCK supercapacitors supply. With WiFi running too, a USB supply near the 470 mA limit could brown out during a send. The barrel jack is the safer supply for this example.
* The SBD session needs a clear view of the sky for the antenna.
* The page is updated once per second (each RMC message), and whenever an SBD session starts or ends.

## How it works

* The web page source (HTML, CSS and JavaScript) is in [web_pages/Example21_9604_Satellite_SBD_WiFi_Gateway](../../web_pages/Example21_9604_Satellite_SBD_WiFi_Gateway). `generate_web_assets_h.py` gzip-compresses it into `web_assets.h` - for both this example and the ESP-IDF example, so they always serve the same page. Run the script after editing the page.
* `SbdPortal.h` holds the code which is the same for Arduino and ESP-IDF: SHA-256 and the password, the JSON reader and writer, the message checks, the MT message formatting, the page connections (the 'write' connection and its token), the shared state and the command queue. It is identical in both examples.
* The web server is `esp_http_server`, with WebSocket support (`CONFIG_HTTPD_WS_SUPPORT`). ESP-IDF v6 does not call the WebSocket URI handler for the handshake, so each new connection is handled by the post-handshake callback (`CONFIG_HTTPD_WS_POST_HANDSHAKE_CB_SUPPORT`): it sends the page its role and the current state. Each embedded file has a URI handler; every other URL (and any other host name) is redirected to `http://192.168.4.1/`. The connection's socket number is its ID.
* The DNS server is a small task with a UDP socket on port 53: it answers every A query with 192.168.4.1. The DHCP server offers the Access Point as the DNS server.
* The WebSocket handler is called from the HTTP server task, not the main loop. `SbdPortal.h` protects the shared state with a mutex and only queues the commands. The 9604 is only ever used from the main loop, which calls `bufferedPoll()`, starts the queued SBD sessions, and sends the state to every page when it changes (with `httpd_queue_work` and `httpd_ws_send_frame_async`).
* When a phone or computer leaves the Access Point (it goes out of range, or its WiFi is turned off), its web page connections are closed straight away. Otherwise they would stay open - and keep the 'write' privileges - until TCP gives up, minutes later. The example notes the IP address the DHCP server gives each station (in RAM only), and closes that address's connections when the station leaves. As a backup, a connection which fails to accept a message is closed. Each state update is queued on the HTTP server task as one work item for all of the pages (the server's work queue holds only six items), at most two updates are queued at a time, and `send_wait_timeout` is 2 seconds - so a connection which stops responding can not stall the web server.
* The result of every SBD session is printed on the console: the status line, any received (MT) message (as text or ASCII-encoded hex) and the number of messages waiting at the gateway.
* `sendReceiveSBDText()` (or `sendReceiveSBDBinary()`, for a HEX message) with `setSBDCallback()` is non-blocking: it writes the message (+SBDW), starts the session (+SBDIX) and returns. `bufferedPoll()` reads any received message into the global `mtBuffer` and calls `sbdCallback()`. For a mailbox check (no message), the library clears the MO buffer first, so an old message is never sent again.

`sdkconfig.defaults` selects a single large app partition (`CONFIG_PARTITION_TABLE_SINGLE_APP_LARGE` - the example is too large for the default 1MB partition), WebSocket support (with the post-handshake callback), 1024 byte request headers, 16 lwIP sockets and WPA3-SAE for the Access Point. If you built the example before these options were added, delete `sdkconfig` so they are applied.

Uses the [sparkfun/sparkfun_iridium_9604_library](https://components.espressif.com/components/sparkfun/sparkfun_iridium_9604_library), [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit) components. The web server, DNS server, WiFi and NVS are part of ESP-IDF. To use a local copy of the Iridium 9604 library instead of the registry version, add an `override_path` to its entry in `main/idf_component.yml`.

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
