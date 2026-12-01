/*
  SparkFun RockBLOCK 9604 Shield - Example22_9604_Ping (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, December 2026.

  This example tests the RockBLOCK 9604 LTE-M (Cat M1) data connection. The Shield must be mounted on the
  RockBLOCK 9604, and the RockBLOCK must have a SIM card with a data plan.

  It is Example8_Ping from the SparkFun Iridium 9604 Library, adapted for the Shield:
    * The 9604 is connected and turned on as in Example20_9604_NMEA_RMC: the RockBLOCK signals are connected
      (RB_ISO), the supercapacitor charger is enabled, the library is given PWR_ON / RESET callbacks (via the
      TCA9555), the example waits 10 seconds, pulses PWR_ON, and retries begin() until the 9604 responds
    * The ESP32-S3 talks to the 9604 on UART1: TXD1 (GPIO17) to the 9604 TXDI, RXD1 (GPIO18) from the 9604 RXDO
    * The LTE Cat M1 RAT is selected (setRAT does nothing if it is already selected)
    * The 9604 has only just been turned on, so the example waits (up to 3 minutes) for it to register on the
      network, instead of stopping straight away as the library example does
    * The PDP context used by the 9604 internal TCP/IP stack (AT+UDCONF=19, normally cid 1) is checked, and
      activated if needed. (See the library Example7_CheckPDPContext)
    * You enter the name (or IP address) of a server on the console. The 9604 pings it (AT+UPING) and the
      library calls process_ping_result() for each +UUPING result URC

  Each Ping result is printed on the console, and on the e-Paper display in this form:

      server name
      IP address
      RTT 123 ms
      TTL 52

  The server name is cut to 18 characters if it is longer.

  The console input is read directly from the USB Serial/JTAG receive FIFO, as in Example06_Serial1Loopback.
  Each character you type is echoed. Press Enter to ping the server.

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
#include <ctype.h>
#include <unistd.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "hal/usb_serial_jtag_ll.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_Iridium_9604.h"
#include "SparkFun_SSD168x_Library.h"
#include "EPaperText.h"

// SfeIPAddress (used by the Ping callback) is inside namespace SparkFun_Iridium_9604
using namespace SparkFun_Iridium_9604;

static const char *TAG = "Example22_9604_Ping";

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
#define REGISTRATION_TIMEOUT_MS 180000  // Wait this long for the 9604 to register on the network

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

// The Ping results, queued by process_ping_result(). The 9604 sends the four results about one second apart, but an e-Paper
// update takes longer than that. So several results can arrive in a single bufferedPoll(): queue them all
struct pingResult_t
{
    int retry;     // The ping number
    int size;      // The ping size in bytes
    char host[64]; // The remote host name
    char ip[16];   // The remote IP address
    int ttl;       // Time To Live (hops)
    long rtt;      // Round Trip Time (ms)
};

#define PING_QUEUE_SIZE 8
static pingResult_t pingQueue[PING_QUEUE_SIZE];
static volatile int pingQueueHead = 0; // The next result is written here
static volatile int pingQueueTail = 0; // The next result is read from here. The queue is empty when head == tail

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

// Milliseconds since boot
static uint32_t millis_now(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000ULL);
}

// Read one character from the USB Serial/JTAG receive FIFO. Returns -1 if no character is available
static int console_read_char(void)
{
    uint8_t c;
    if (usb_serial_jtag_ll_read_rxfifo(&c, 1) == 1)
        return c;
    return -1;
}

// Send any partial line (e.g. echoed characters) to the console now
static void console_flush(void)
{
    fflush(stdout);
    fsync(fileno(stdout));
}

// Callback: process_ping_result is called by bufferedPoll when a +UUPING result URC arrives.
// Queue the result, so it can be printed and displayed in the main loop
static void process_ping_result(int retry, int p_size, std::string remote_hostname, SfeIPAddress ip, int ttl, long rtt)
{
    int next = (pingQueueHead + 1) % PING_QUEUE_SIZE;
    if (next == pingQueueTail) // Queue full? Discard the result
        return;
    pingResult_t *r = &pingQueue[pingQueueHead];
    r->retry = retry;
    r->size = p_size;
    strlcpy(r->host, remote_hostname.c_str(), sizeof(r->host));
    snprintf(r->ip, sizeof(r->ip), "%d.%d.%d.%d", ip[0], ip[1], ip[2], ip[3]);
    r->ttl = ttl;
    r->rtt = rtt;
    pingQueueHead = next;
}

// Show one line on the e-Paper display (and the console)
static void show_line(const char *line)
{
    ePaper.printf("%s", line);
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
}

// Print one Ping result to the console and the e-Paper display
static void show_ping(const pingResult_t &pingResult)
{
    printf("\nPing Result:  Retry #:%d  Ping Size (Bytes):%d  Remote Host:\"%s\"  IP Address:\"%s\"  Time To Live (hops):%d  Round Trip (ms):%ld\n",
           pingResult.retry, pingResult.size, pingResult.host, pingResult.ip, pingResult.ttl, pingResult.rtt);

    // Print the four lines. Each printf scrolls the lines up by one, so the first line printed ends up at the top.
    // Each line is also echoed to the console
    ePaper.printf("%.18s", pingResult.host);
    ePaper.printf("%s", pingResult.ip);
    ePaper.printf("RTT %ld ms", pingResult.rtt);
    ePaper.printf("TTL %d", pingResult.ttl);

    // Send the four lines to the display (partial update), then deep sleep
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();
}

// Stop here forever
static void freeze(const char *message)
{
    ESP_LOGE(TAG, "%s", message);
    while (true)
        delay_ms(1000);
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
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example22_9604_Ping");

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

    // This example needs LTE Cat M1. setRAT does nothing if LTE Cat M1 is already selected.
    // (If the RAT does need to be changed, setRAT reboots the module - which takes a few seconds.)
    if (myModule.setRAT(IRIDIUM_9604_RAT_LTE_CAT_M1) != IRIDIUM_9604_SUCCESS)
        freeze("Unable to select the LTE Cat M1 radio access technology! Freezing...");

    // Wait for the 9604 to register on the network. It has only just been turned on, so this can take a while
    show_line("Waiting for LTE");
    std::string currentOperator = "";
    uint32_t registrationStart = millis_now();
    while (myModule.getOperator(&currentOperator) != IRIDIUM_9604_SUCCESS)
    {
        if (millis_now() - registrationStart > REGISTRATION_TIMEOUT_MS)
            freeze("The Iridium 9604 did not connect to an operator. Check the SIM card and the LTE antenna. Freezing...");
        ESP_LOGI(TAG, "Not yet connected to an operator. Waiting...");
        delay_ms(5000);
    }
    ESP_LOGI(TAG, "Connected to: %s", currentOperator.c_str());
    ePaper.printf("%.18s", currentOperator.c_str());
    if (!ePaper.update())
        ESP_LOGW(TAG, "Display update timed out");
    ePaper.deepSleep();

    // The Iridium 9604 does not support the SARA-R5's AT+UPSD / AT+UPSDA data profiles. Its internal TCP/IP stack uses
    // the PDP (Packet Data Protocol) context set by AT+UDCONF=19 (cid 1 - the default EPS bearer), which the network
    // activates during the LTE attach. Check that PDP context is active - and activate it if it is not
    int pdpCid = 1;
    if (myModule.getDefaultPDPcontext(&pdpCid) != IRIDIUM_9604_SUCCESS)
        ESP_LOGW(TAG, "getDefaultPDPcontext failed. Assuming PDP context 1");
    bool pdpActive = false;
    if ((myModule.getPDPcontextState(pdpCid, &pdpActive) != IRIDIUM_9604_SUCCESS) || !pdpActive)
    {
        ESP_LOGI(TAG, "Activating PDP context %d", pdpCid);
        if (myModule.activatePDPcontext(true, pdpCid) != IRIDIUM_9604_SUCCESS)
            freeze("activatePDPcontext failed! Freezing...");
    }

    // Set a callback to process the Ping results
    myModule.setPingCallback(&process_ping_result);

    show_line("Enter server name");

    char pingMe[64] = {0}; // The name of the server we are going to ping
    size_t pingLen = 0;
    printf("\nEnter the name of the server you want to ping (followed by Enter): \n");
    console_flush();

    while (true)
    {
        int c = console_read_char();
        if ((c == '\r') || (c == '\n')) // Enter: ping the server
        {
            if (pingLen > 0)
            {
                printf("\nPinging %s\n", pingMe);
                console_flush();
                myModule.ping(pingMe); // Use the default parameters: 4 pings of 32 bytes. Timeout 5 seconds. TTL 32
            }
            pingLen = 0; // Clear the server name for the next try
            pingMe[0] = 0;
        }
        else if (((c == '\b') || (c == 0x7F)) && (pingLen > 0)) // Backspace / Delete
        {
            pingMe[--pingLen] = 0;
            printf("\b \b");
            console_flush();
        }
        else if ((c >= 0) && isprint(c) && (pingLen < (sizeof(pingMe) - 1)))
        {
            pingMe[pingLen++] = (char)c;
            pingMe[pingLen] = 0;
            putchar(c); // Echo it
            console_flush();
        }

        myModule.bufferedPoll(); // Process the +UUPING URCs. This calls process_ping_result

        if (pingQueueTail != pingQueueHead) // Print and display the next queued result
        {
            show_ping(pingQueue[pingQueueTail]);
            pingQueueTail = (pingQueueTail + 1) % PING_QUEUE_SIZE;
        }

        delay_ms(1);
    }
}
