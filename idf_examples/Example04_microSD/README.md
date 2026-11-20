# Example04_microSD (ESP-IDF)

## What it does

This example expands on Example03_e-Paper.

1. Deselects every device on the shared SPI bus, enables peripheral power (VP_EN) and configures the TCA9555, as in Example03.
2. Clears the e-Paper display with a **full** update. All later updates are **partial**: faster, and without the black-white reversals of a full update.
3. Updating the display at **1 line per second**:
    * Reads **SD_DET** (GPIO42). If no card is inserted (SD_DET low), it prints "No card inserted", and checks again every second until a card is inserted.
    * Mounts the card and prints "Files:", then the names of the files in the root folder, one per line. Folder names end with `/`.
    * Prints the used space and the free space on the card, in Bytes (for example `Used 1310720 B`).
4. Places the e-Paper display into deep sleep after each line is printed.
5. If the card is removed, it goes back to checking for a card every second.

If the card can't be mounted, it prints "Card mount failed" and tries again every second. The card is never formatted.

## How it works

The microSD card and the e-Paper display share the SPI bus (SCLK GPIO12, PICO GPIO11, POCI GPIO13). Each has its own chip select: SD_CS (GPIO10) and the e-Paper CS (GPIO15). Both are powered by the 3.3V_P peripheral rail. SD_DET has an external 10k pull-down and reads high when a card is inserted.

A small state machine works out the next line to print: waiting for a card, listing the files, then the used space, then the free space. The main loop runs it once per second, prints the line with `ePaper.printf()` (a partial update), then puts the display into deep sleep. The used space is read once, because scanning the FAT can take a while on a large card.

The e-Paper text utilities are in `EPaperText.h`, the same file as in Example03_e-Paper. Names longer than 18 characters are truncated on the display.

The card is mounted with the standard ESP-IDF SD SPI host and FAT VFS (`esp_vfs_fat_sdspi_mount`, at `/sdcard`, 4 MHz) on the SPI bus that the e-Paper display already uses. The files are listed with `opendir()` / `readdir()`, and the space comes from `esp_vfs_fat_info()`. `sdkconfig.defaults` turns on FAT long file name support so the full names are listed.

Uses the [sparkfun/sparkfun_ssd168x_library](https://components.espressif.com/components/sparkfun/sparkfun_ssd168x_library) component (ESP-IDF v5.3 or later) and [espressif/esp_io_expander_tca95xx_16bit](https://components.espressif.com/components/espressif/esp_io_expander_tca95xx_16bit).

Build with `idf.py set-target esp32s3`, then `idf.py build flash monitor`.
