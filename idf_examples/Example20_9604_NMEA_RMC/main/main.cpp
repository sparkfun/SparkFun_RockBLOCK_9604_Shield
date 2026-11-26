/*
  SparkFun RockBLOCK 9604 Shield - Example20_9604_NMEA_RMC (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example tests communication with the RockBLOCK 9604. The Shield must be mounted on the RockBLOCK 9604.

  It is a hybrid of Example09_SerialGNSS and NMEA_Example1_Callback_RMC from the SparkFun Iridium 9604 Library:
    * The ESP32-S3 talks to the 9604 on UART1: TXD1 (GPIO17) to the 9604 TXDI, RXD1 (GPIO18) from the 9604 RXDO.
      These signals pass through the 74CBTLV1G125 bus switches (U2 and U16), which are enabled by RB_ISO
      (TCA9555 P16) being low
    * The 9604 has a built-in GNSS. The library turns it on (AT+UGPS) and enables the NMEA RMC message as an
      Unsolicited Result Code (AT+UGNMEA="RMC",1,2): +UUGNMEA: "$GNRMC,..."
    * The library calls rmc_callback() each time an RMC message arrives. The callback extracts the fields by name

  The RockBLOCK 9604 is powered from the Shield's 5V, through its own supercapacitor charger. The charger is
  enabled by RB_~CHG_EN (GPIO21) being low. The 9604 does not respond until the supercapacitors are charged,
  so this example waits 10 seconds before it turns the 9604 on.

  The 9604 does not always turn itself on when it is powered: e.g. if it was powered down with AT+CPWROFF
  (modulePowerOff(), as in the library's Satellite_Example5_Sleep) and the RockBLOCK supercapacitors kept it powered,
  it stays off until its PWR_ON pin is pulsed low. So, like Satellite_Example5_Sleep, this example calls
  modulePowerOn() to pulse PWR_ON, then waits 5 seconds for the 9604 to start, before it tries to begin
  communication. The library holds PWR_ON low for 200ms to turn the 9604 on. (Turning it off needs PWR_ON held
  low for 3.2s - powerOff().)

  The 9604 PWR_ON and RESET signals are driven through the TCA9555 port expander, not by ESP32-S3 GPIO pins.
  The library is given two callbacks (setPowerOnPinWriteCallback and setResetPinWriteCallback) which drive
  RB_PWR_ON_IN and RB_RESET. Driving either expander pin high asserts the 9604 signal (pulls it low, through a FET),
  so the callbacks invert the level the library asks for. This example uses modulePowerOn(). The callbacks also let
  you use powerOff() and hwReset() if you need to.

  This example:
    * Drives RB_~CHG_EN (GPIO21) high to disable the RockBLOCK supercapacitor charger
    * Starts the 9604 UART (UART1) straight away, so TXD1 (RB_TXDI) idles high from the start
    * Drives VP_EN high to enable the peripheral power (for the e-Paper display)
    * Waits 1 second, then prints a welcome message
    * Clears the e-Paper display with a full update. All later updates are partial updates
    * Configures the TCA9555 port expander:
        * RGB_R, RGB_G, RGB_B and BUZZER: outputs, driven low (RGB LED and buzzer off)
        * RB_PWR_ON_IN (P11): output, driven low. (High would toggle the 9604 power)
        * RB_RESET (P12): output, driven low. (High would reset the 9604)
        * RB_ISO (P16): output, driven low - to connect the RockBLOCK 9604 signals to the ESP32-S3
      Each pin's level is set before it is made an output, so it does not glitch high
    * Drives RB_~CHG_EN low to enable the RockBLOCK supercapacitor charger
    * Passes the PWR_ON and RESET pin write callbacks to the library
    * Prints "Waiting 10 secs" (e-Paper display and console), and waits 10 seconds for the supercapacitors to charge
    * Prints "Power on 9604" (e-Paper display and console), calls modulePowerOn() to pulse PWR_ON, and waits 5 seconds
    * Prints "Begin 9604 comms" (e-Paper display and console)
    * Tries to begin communication with the 9604 until it responds. After every 10 failed attempts, it calls
      modulePowerOn() again and waits 5 seconds - in case the supercapacitors were not charged at the first pulse
    * Turns the 9604 GNSS on, enables the NMEA RMC message as a URC, and registers the RMC callback
    * Each time an RMC message arrives, prints its status, then the time, date, latitude and longitude, on the
      console and on the e-Paper display, in this form:

          HH:MM:SS
          YYYY/MM/DD
          Lat DD.DDDDDDD N
          Lon DDD.DDDDDDD E

      The time and date are zero-padded. The latitude and longitude are not. They are in degrees, with 7 decimal
      places, followed by N or S, and E or W. If any of the RMC time, date, latitude or longitude fields are empty
      (e.g. before the GNSS has a fix), "--:--:--", "----/--/--", "Lat No Fix" or "Lon No Fix" is shown instead

  The e-Paper display uses the four-line text buffer from Example03 and Example04 (EPaperText.h),
  with the 10x20 font: four lines of up to 18 characters. The display is placed into deep sleep after each update.

  Uses the sparkfun/sparkfun_iridium_9604_library, sparkfun/sparkfun_ssd168x_library and
  espressif/esp_io_expander_tca95xx_16bit components (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_Iridium_9604.h"
#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"

static const char *TAG = "Example20_9604_NMEA_RMC";

#define PIN_EXT_CS_1 GPIO_NUM_1    // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2    // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4       // VP_EN       : High enables 3.3V_P - the e-Paper display (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5     // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6      // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7       // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8     // SDA - main I2C bus (TCA9555)
#define PIN_I2C_SCL GPIO_NUM_9     // SCL - main I2C bus (TCA9555)
#define PIN_SD_CS GPIO_NUM_10      // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11   // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12   // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13   // SPI POCI (MISO)
#define PIN_EP_CS GPIO_NUM_15      // e-Paper CS# (chip select)
#define PIN_SERIAL1_TX GPIO_NUM_17 // TXD1 - to the RockBLOCK TXDI (via U2)
#define PIN_SERIAL1_RX GPIO_NUM_18 // RXD1 - from the RockBLOCK RXDO (via U16)
#define PIN_RB_CHG_EN GPIO_NUM_21  // RB_~CHG_EN  : RockBLOCK supercapacitor charger enable - active low. High disables the charger

#define MODULE_UART UART_NUM_1          // "Serial1"
#define MODULE_BAUD 115200              // The 9604 defaults to 115200 baud
#define MODULE_UART_RX_BUFFER_SIZE 4096 // The e-Paper update blocks the loop for a while: a large buffer holds the 9604 data until it can be read
#define CHARGE_WAIT_MS 10000            // Wait for the supercapacitors to charge before the first begin attempt
#define MODULE_START_MS 5000            // After modulePowerOn(), give the 9604 this long to start (as in the library's Satellite_Example5_Sleep)
#define BEGIN_RETRY_MS 1000             // If a begin attempt fails, wait this long before the next
#define POWER_ON_RETRY_ATTEMPTS 10      // After this many failed begin attempts, pulse PWR_ON again

#define SHARED_SPI_HOST SPI2_HOST

#define TCA9555_ADDRESS 0x20

#define EXP_BUZZER IO_EXPANDER_PIN_NUM_8        // P10
#define EXP_RB_PWR_ON_IN IO_EXPANDER_PIN_NUM_9  // P11 - RockBLOCK On/Off input. Driving it high toggles the 9604 power
#define EXP_RB_RESET IO_EXPANDER_PIN_NUM_10     // P12 - RockBLOCK manual reset FET gate. Driving it high resets the 9604
#define EXP_RGB_B IO_EXPANDER_PIN_NUM_11        // P13
#define EXP_RGB_R IO_EXPANDER_PIN_NUM_12        // P14
#define EXP_RGB_G IO_EXPANDER_PIN_NUM_13        // P15
#define EXP_RB_ISO IO_EXPANDER_PIN_NUM_14       // P16 - ~OE of the RockBLOCK signal switches. Low connects the 9604 signals
#define EXP_LED_BUZZER ((uint32_t)(EXP_BUZZER | EXP_RGB_R | EXP_RGB_G | EXP_RGB_B))
#define EXP_RB_CONTROL ((uint32_t)(EXP_RB_PWR_ON_IN | EXP_RB_RESET))
#define EXP_ALL_PINS 0xFFFFUL

// The 9604. The Shield does not connect the 9604 power and reset pins to the ESP32-S3 (they are on the TCA9555),
// so the library is not given a power or reset pin (-1). The pin write callbacks are used instead (see below).
// maxInitTries is 0: each begin() is a single, quick attempt at MODULE_BAUD. With the default of 9, a failed begin()
// can take minutes - and, because the library can now drive PWR_ON, it would also try power-cycling the 9604.
// The loop in app_main() retries until the 9604 responds
static SFE_IRIDIUM_9604 myModule(-1, -1, 0);

static EPaperText ePaper;

static esp_io_expander_handle_t expander = NULL; // The TCA9555

// The most recent RMC fields, copied by rmc_callback()
static struct
{
    char time[16];  // hhmmss.ss (UTC)
    char date[8];   // ddmmyy (UTC)
    char status[2]; // A = valid, V = not valid (no fix)
    char lat[16];   // Latitude in degrees (the library converts ddmm.mmmmm to degrees). Empty if no fix
    char NS[2];     // N or S
    char lon[16];   // Longitude in degrees. Empty if no fix
    char EW[2];     // E or W
} rmc;
static volatile bool rmcReceived = false;

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

// Configure a pin as an output and drive it high, without a low glitch
static void pin_output_high(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_level(pin, 1); // Set the level before making the pin an output
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);
}

// Create the I2C master bus (for the TCA9555)
static i2c_master_bus_handle_t create_i2c_bus(void)
{
    i2c_master_bus_config_t bus_cfg = {};
    bus_cfg.i2c_port = I2C_NUM_0;
    bus_cfg.sda_io_num = PIN_I2C_SDA;
    bus_cfg.scl_io_num = PIN_I2C_SCL;
    bus_cfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bus_cfg.glitch_ignore_cnt = 7;
    bus_cfg.flags.enable_internal_pullup = true; // The Shield has 2.2k pull-ups too (JP5)
    i2c_master_bus_handle_t i2c_bus = NULL;
    ESP_ERROR_CHECK(i2c_new_master_bus(&bus_cfg, &i2c_bus));
    return i2c_bus;
}

// Configure TCA9555 pins as outputs, driven low, without a high glitch.
// esp_io_expander_set_level() only changes the level of pins which are already outputs, and the component sets the
// output register to 0xFFFF when it is created. Making the pins outputs first would drive them high briefly - which
// would toggle the 9604 power (RB_PWR_ON_IN) or reset it (RB_RESET). So write the output register directly
// (write_output_reg) to set the levels low while the pins are still inputs, then make them outputs
static void expander_outputs_low(uint32_t pins)
{
    uint32_t output = 0;
    ESP_ERROR_CHECK(expander->read_output_reg(expander, &output)); // The component's copy of the output register
    ESP_ERROR_CHECK(expander->write_output_reg(expander, output & ~pins));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, pins, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, pins, 0));
}

// TCA9555: RGB_R, RGB_G, RGB_B, BUZZER, RB_PWR_ON_IN and RB_RESET outputs, driven low. Then RB_ISO output, driven low.
// All other pins inputs
static bool configure_expander(i2c_master_bus_handle_t i2c_bus)
{
    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
        return false;

    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander)); // All pins inputs
    expander_outputs_low(EXP_LED_BUZZER); // RGB LED and buzzer off
    expander_outputs_low(EXP_RB_CONTROL); // Do not toggle the 9604 power, do not reset the 9604
    expander_outputs_low(EXP_RB_ISO);     // Connect the RockBLOCK 9604 signals to the ESP32-S3
    return true;
}

// Library callback: write the 9604 PWR_ON pin. state is the level the 9604 PWR_ON pin should see:
// false = pull PWR_ON low (asserted); true = release PWR_ON.
// On the Shield, driving RB_PWR_ON_IN high turns on a FET on the RockBLOCK which pulls PWR_ON low.
// So RB_PWR_ON_IN is the inverse of state
static void power_on_pin_write(bool state)
{
    esp_io_expander_set_level(expander, EXP_RB_PWR_ON_IN, state ? 0 : 1);
}

// Library callback: write the 9604 RESET pin. state is the level the 9604 RESET_N pin should see:
// false = pull RESET_N low (asserted); true = release RESET_N.
// On the Shield, driving RB_RESET high turns on FET Q5, which pulls the RockBLOCK manual reset (~MR) low.
// So RB_RESET is the inverse of state
static void reset_pin_write(bool state)
{
    esp_io_expander_set_level(expander, EXP_RB_RESET, state ? 0 : 1);
}

// Callback: rmc_callback is called by bufferedPoll (via checkCallbacks) when a new RMC message has arrived.
// Copy the fields, so they can be printed and displayed in the main loop
static void rmc_callback(SparkFun_Iridium_9604::nmeaCallbackDataCommon_t *theData)
{
    SparkFun_Iridium_9604::nmeaMessage *msg = myModule.getNmeaMessagePtr(theData);

    strlcpy(rmc.time, myModule.getNmeaMessageFieldCallback(msg, "time").c_str(), sizeof(rmc.time));
    strlcpy(rmc.date, myModule.getNmeaMessageFieldCallback(msg, "date").c_str(), sizeof(rmc.date));
    strlcpy(rmc.status, myModule.getNmeaMessageFieldCallback(msg, "status").c_str(), sizeof(rmc.status));
    strlcpy(rmc.lat, myModule.getNmeaMessageFieldCallback(msg, "lat").c_str(), sizeof(rmc.lat));
    strlcpy(rmc.NS, myModule.getNmeaMessageFieldCallback(msg, "NS").c_str(), sizeof(rmc.NS));
    strlcpy(rmc.lon, myModule.getNmeaMessageFieldCallback(msg, "lon").c_str(), sizeof(rmc.lon));
    strlcpy(rmc.EW, myModule.getNmeaMessageFieldCallback(msg, "EW").c_str(), sizeof(rmc.EW));

    rmcReceived = true;
}

// Print the RMC data to the console and the e-Paper display
static void show_rmc(void)
{
    printf("\nRMC status: %s (%s)\n", rmc.status[0] ? rmc.status : "-", (rmc.status[0] == 'A') ? "valid fix" : "no fix");

    // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
    // Each line is also echoed to the console

    // Time: hhmmss.ss -> HH:MM:SS
    if (strlen(rmc.time) >= 6)
        ePaper.printf("%.2s:%.2s:%.2s", &rmc.time[0], &rmc.time[2], &rmc.time[4]);
    else
        ePaper.printf("--:--:--");

    // Date: ddmmyy -> YYYY/MM/DD
    if (strlen(rmc.date) == 6)
        ePaper.printf("20%.2s/%.2s/%.2s", &rmc.date[4], &rmc.date[2], &rmc.date[0]);
    else
        ePaper.printf("----/--/--");

    // Latitude and longitude: degrees with 7 decimal places, no zero padding, then N / S or E / W
    if (rmc.lat[0] != 0)
        ePaper.printf("Lat %.7f %s", atof(rmc.lat), rmc.NS);
    else
        ePaper.printf("Lat No Fix");
    if (rmc.lon[0] != 0)
        ePaper.printf("Lon %.7f %s", atof(rmc.lon), rmc.EW);
    else
        ePaper.printf("Lon No Fix");

    // Send the four lines to the display (partial update), then deep sleep
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
}

extern "C" void app_main(void)
{
    // Disable the RockBLOCK supercapacitor charger (RB_~CHG_EN high) until the RockBLOCK signals are configured
    pin_output_high(PIN_RB_CHG_EN);

    // Configure the 9604 UART ("Serial1") on the RockBLOCK pins now, so TXD1 (RB_TXDI) idles high from the start - not
    // low (undriven) while the example waits for the supercapacitors to charge. 8 data bits, no parity, 1 stop bit
    uart_config_t uart_cfg = {};
    uart_cfg.baud_rate = MODULE_BAUD;
    uart_cfg.data_bits = UART_DATA_8_BITS;
    uart_cfg.parity = UART_PARITY_DISABLE;
    uart_cfg.stop_bits = UART_STOP_BITS_1;
    uart_cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    uart_cfg.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_driver_install(MODULE_UART, MODULE_UART_RX_BUFFER_SIZE, 0, 0, NULL, 0)); // RX buffer, no TX buffer
    ESP_ERROR_CHECK(uart_param_config(MODULE_UART, &uart_cfg));
    ESP_ERROR_CHECK(uart_set_pin(MODULE_UART, PIN_SERIAL1_TX, PIN_SERIAL1_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
    // The bus switch only passes a high level of about 2.3 - 2.5V: the internal pull-up takes RXD1 to a full 3.3V
    gpio_pullup_en(PIN_SERIAL1_RX);

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // Enable peripheral power - for the e-Paper display
    pin_output_high(PIN_VP_EN);

    // Let the power stabilize, and give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example20_9604_NMEA_RMC");

    // Initialize the SPI bus and start the e-Paper display
    spi_bus_config_t spi_cfg = {};
    spi_cfg.mosi_io_num = PIN_SPI_PICO;
    spi_cfg.miso_io_num = PIN_SPI_POCI;
    spi_cfg.sclk_io_num = PIN_SPI_SCLK;
    spi_cfg.quadwp_io_num = -1;
    spi_cfg.quadhd_io_num = -1;
    ESP_ERROR_CHECK(spi_bus_initialize(SHARED_SPI_HOST, &spi_cfg, SPI_DMA_CH_AUTO));

    if (!ePaper.begin(SHARED_SPI_HOST, PIN_EP_CS, PIN_EP_DC, PIN_EP_RES, PIN_EP_BUSY))
    {
        ESP_LOGE(TAG, "e-Paper begin failed. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "e-Paper begin success");

    // Clear the screen with a full update. This also sets the background for the partial updates
    ePaper.clearScreen();
    ePaper.deepSleep();

    // From now on: partial updates, and send all four lines to the display with a single update()
    ePaper.setPartialUpdates(true);
    ePaper.setAutoUpdate(false);

    // TCA9555
    i2c_master_bus_handle_t i2c_bus = create_i2c_bus();
    if (!configure_expander(i2c_bus))
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "TCA9555 configured. RockBLOCK signals connected");

    // Enable the RockBLOCK supercapacitor charger (RB_~CHG_EN low)
    gpio_set_level(PIN_RB_CHG_EN, 0);
    ESP_LOGI(TAG, "RockBLOCK supercapacitor charger enabled");

    // Pass the PWR_ON and RESET pin write callbacks to the library
    myModule.setPowerOnPinWriteCallback(&power_on_pin_write);
    myModule.setResetPinWriteCallback(&reset_pin_write);

    // Give the supercapacitors time to charge. (ePaper.printf also prints the line on the console)
    ePaper.printf("Waiting 10 secs");
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
    delay_ms(CHARGE_WAIT_MS);

    // Turn the 9604 on: pulse PWR_ON (through power_on_pin_write), as in the library's Satellite_Example5_Sleep.
    // The 9604 does not always turn itself on - e.g. after AT+CPWROFF it stays off until PWR_ON is pulsed
    ePaper.printf("Power on 9604");
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
    myModule.modulePowerOn();
    delay_ms(MODULE_START_MS); // Give the 9604 time to start

    ePaper.printf("Begin 9604 comms");
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();

    // Try to begin communication with the 9604 until it responds.
    // If the supercapacitors were not charged when PWR_ON was pulsed, the 9604 may still be off: pulse it again every
    // POWER_ON_RETRY_ATTEMPTS failed attempts
    // myModule.enableDebugging(); // Uncomment this line to enable helpful debug messages on the console
    int attempt = 0;
    while (true)
    {
        attempt++;
        ESP_LOGI(TAG, "Begin attempt %d...", attempt);
        if (myModule.begin(MODULE_UART, MODULE_BAUD))
            break;
        ESP_LOGW(TAG, "No response from the 9604. Retrying...");
        if ((attempt % POWER_ON_RETRY_ATTEMPTS) == 0)
        {
            ESP_LOGI(TAG, "Pulsing PWR_ON again to turn the 9604 on...");
            myModule.modulePowerOn();
            delay_ms(MODULE_START_MS);
        }
        else
            delay_ms(BEGIN_RETRY_MS);
    }
    ESP_LOGI(TAG, "Iridium 9604 connected!");

    // Turn the GNSS on. The NMEA messages are sent to the UART which started the GNSS (with AT+UGPS)
    // On the Iridium 9604, the GNSS may already be on: the satellite stack uses it to find its location.
    // gpsPower does nothing if the GNSS is already on.
    if (myModule.gpsPower(true) != IRIDIUM_9604_SUCCESS)
        ESP_LOGW(TAG, "gpsPower failed! Continuing anyway...");

    // Enable the NMEA RMC message as a URC: one message per navigation solution (rate 1)
    if (myModule.setNMEAoutput("RMC", 1, IRIDIUM_9604_NMEA_OUTPUT_URC) != IRIDIUM_9604_SUCCESS)
        ESP_LOGW(TAG, "setNMEAoutput failed!");

    // Set up a callback for NMEA RMC messages. Call rmc_callback() each time one arrives.
    // Note: this does not enable the RMC message (setNMEAoutput does that). All this does is register the callback.
    myModule.setNmeaCallbackPtr("RMC", &rmc_callback);

    ESP_LOGI(TAG, "Waiting for NMEA RMC messages...");

    while (true)
    {
        myModule.bufferedPoll(); // Process the +UUGNMEA URCs. bufferedPoll calls checkCallbacks to call the callback(s)

        if (rmcReceived)
        {
            rmcReceived = false;
            show_rmc();
        }

        delay_ms(50);
    }
}
