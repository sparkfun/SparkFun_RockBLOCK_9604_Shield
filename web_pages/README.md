# Web pages

## Example21_9604_Satellite_SBD_WiFi_Gateway

The captive portal web page for [Example21_9604_Satellite_SBD_WiFi_Gateway](../examples/Example21_9604_Satellite_SBD_WiFi_Gateway) (Arduino) and [Example21_9604_Satellite_SBD_WiFi_Gateway](../idf_examples/Example21_9604_Satellite_SBD_WiFi_Gateway) (ESP-IDF):

* `index.html` - the page
* `style.css` - a small Bootstrap-like stylesheet
* `app.js` - the page script: the WebSocket connection to the ESP32-S3, and the buttons
* `generate_web_assets_h.py` - gzip-compresses the three files into `web_assets.h`, for both examples

The Access Point has no internet connection, so everything the page needs is embedded in the firmware. Nothing is loaded from the internet: the Content-Security-Policy sent by the examples only allows the page's own files.

After editing the page, run:

```
python generate_web_assets_h.py
```

The script writes `examples/Example21_9604_Satellite_SBD_WiFi_Gateway/web_assets.h` and `idf_examples/Example21_9604_Satellite_SBD_WiFi_Gateway/main/web_assets.h`, so the two examples always serve the same page.

The WebSocket messages (JSON):

| Direction | Message | Contents |
| :--- | :--- | :--- |
| ESP32-S3 to page | `hello` | The SSID; whether this page has the 'write' privileges; the session token (the 'write' page only) |
| ESP32-S3 to page | `state` | Time, date, latitude / N S, longitude / E W, whether any page has the 'write' privileges (`writer`: a read only page reconnects after a random delay when it is false), SBD session in progress, status text, waiting message count (-1 = unknown), latest MT message, and whether it is ASCII-encoded hex |
| ESP32-S3 to page | `reject` | Why a command was rejected |
| ESP32-S3 to page | `full` | Too many pages are connected |
| Page to ESP32-S3 | `send` | The session token and the message (an empty message is a mailbox check) |
| Page to ESP32-S3 | `check` | The session token |
