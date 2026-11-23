/*
  EPaperText.h - simple four-line text terminal for the SparkFun RockBLOCK 9604 Shield e-Paper display

  The GoodDisplay GDEM0097T61 0.97" (184x88 pixels, SSD1680) e-Paper display is used in its rotated
  (landscape) orientation with the 10x20 font: four lines of up to 18 characters.

  The same file builds for the Arduino IDE (arduino-esp32) and for the ESP-IDF, using the
  SparkFun SSD168x Library / Component.

  Usage:
    EPaperText ePaper;
    ePaper.begin(...);              // The same arguments as SSD1680SPI184x88Rotated::begin()
    ePaper.printf("Hello %d", 42);  // Scroll the bottom three lines up, print on the bottom line, update the display
    ePaper.clearScreen();           // Quick erase of all four lines
    ePaper.deepSleep();             // Wait for the update to finish, then place the display into deep sleep

  The text is held in a simple 2D char array: lines[4][18 + 1].

  License: Please see LICENSE.md in the root of this repo for details.
*/

#pragma once

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "SparkFun_SSD168x_Library.h"
#include "res/qw_ep_fnt_10x20.h"

#if !defined(ARDUINO) // Native ESP-IDF
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#endif

class EPaperText
{
  public:
    static const int NUM_LINES = 4;      // 88 pixels / 20 pixel font height
    static const int CHARS_PER_LINE = 18; // 184 pixels / 10 pixel font width
    static const int LINE_HEIGHT = 20;    // 10x20 font

    // The display. Public so the full SSD168x graphics API is still available
    SSD1680SPI184x88Rotated device;

    // Start the display - takes the same arguments as SSD1680SPI184x88Rotated::begin()
    // (begin() performs a full update which clears the display)
    template <typename... Args> bool begin(Args... args)
    {
        if (!device.begin(args...))
            return false;
        device.setFont(QW_EP_FONT_10X20);
        clearLines();
        return true;
    }

    // Full updates (default) give the cleanest image but flash black-white.
    // Partial updates are much faster and don't flash. Do a full update first (e.g. clearScreen())
    // to set the background for the partial updates
    void setPartialUpdates(bool partial)
    {
        _partial = partial;
    }

    // If autoUpdate is true (default), printf and clearScreen update the display immediately.
    // If false, call update() to send the text to the display
    void setAutoUpdate(bool autoUpdate)
    {
        _autoUpdate = autoUpdate;
    }

    // Echo each printed line to the console (Serial / stdout). Default: true
    void setEcho(bool echo)
    {
        _echo = echo;
    }

    // Quick erase of the four lines of text
    void clearScreen(void)
    {
        clearLines();
        if (_autoUpdate)
            update();
    }

    // Scroll the bottom three lines up by one (erasing the top line), then printf to the bottom line.
    // The text is truncated to 18 characters. Line endings are removed.
    // Returns the number of characters placed on the line
    int printf(const char *format, ...) __attribute__((format(printf, 2, 3)))
    {
        char buf[129];
        va_list args;
        va_start(args, format);
        vsnprintf(buf, sizeof(buf), format, args);
        va_end(args);

        // Scroll up
        for (int line = 0; line < NUM_LINES - 1; line++)
            memcpy(_lines[line], _lines[line + 1], sizeof(_lines[line]));

        // Copy the printable characters onto the bottom line
        int n = 0;
        for (const char *p = buf; (*p != '\0') && (n < CHARS_PER_LINE); p++)
        {
            if ((*p == '\r') || (*p == '\n'))
                continue;
            _lines[NUM_LINES - 1][n++] = ((*p >= ' ') && (*p <= '~')) ? *p : '?';
        }
        _lines[NUM_LINES - 1][n] = '\0';

        if (_echo)
            consolePrintln(_lines[NUM_LINES - 1]);

        if (_autoUpdate)
            update();

        return n;
    }

    // Draw the four lines into the graphics buffer and send them to the display.
    // Waits for the update to complete. Returns false if the display stayed busy
    bool update(void)
    {
        device.erase();
        for (int line = 0; line < NUM_LINES; line++)
        {
            if (_lines[line][0] != '\0')
                device.text(0, line * LINE_HEIGHT, _lines[line]);
        }
        device.display(_partial); // display() wakes the display from deep sleep if needed
        return waitWhileBusy();
    }

    // Wait for any update to finish, then place the display into deep sleep (Mode 1: RAM retained).
    // The next update wakes it automatically
    void deepSleep(void)
    {
        waitWhileBusy();
        device.deepSleep();
    }

    // Read a line of text (0 = top)
    const char *line(int line)
    {
        if ((line < 0) || (line >= NUM_LINES))
            return "";
        return _lines[line];
    }

  private:
    char _lines[NUM_LINES][CHARS_PER_LINE + 1];
    bool _partial = false;
    bool _autoUpdate = true;
    bool _echo = true;

    void clearLines(void)
    {
        memset(_lines, 0, sizeof(_lines));
    }

    bool waitWhileBusy(unsigned long timeout_ms = 10000)
    {
        unsigned long start = nowMillis();
        while (device.isBusy())
        {
            if ((nowMillis() - start) > timeout_ms)
                return false;
            sleepMillis(10);
        }
        return true;
    }

#if defined(ARDUINO)
    static unsigned long nowMillis(void)
    {
        return millis();
    }
    static void sleepMillis(unsigned long ms)
    {
        delay(ms);
    }
    static void consolePrintln(const char *text)
    {
        Serial.println(text);
    }
#else
    static unsigned long nowMillis(void)
    {
        return (unsigned long)(esp_timer_get_time() / 1000ULL);
    }
    static void sleepMillis(unsigned long ms)
    {
        TickType_t ticks = pdMS_TO_TICKS(ms);
        vTaskDelay(ticks > 0 ? ticks : 1);
    }
    static void consolePrintln(const char *text)
    {
        ::printf("%s\n", text);
    }
#endif
};
