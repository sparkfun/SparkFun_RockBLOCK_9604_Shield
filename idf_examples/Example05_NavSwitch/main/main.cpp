/*
  SparkFun RockBLOCK 9604 Shield - Example05_NavSwitch (ESP-IDF)

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  What this example tests:
    * The five button Nav Switch (SW5): LEFT, DOWN, CENTER, RIGHT and UP
      These are connected to the TCA9555 port expander P00 - P04. Each button connects its pin to GND
      when pressed. There are no external pull-ups: the TCA9555 internal 100k pull-ups hold the pins high,
      so a button reads low when it is pressed
    * The TCA9555 interrupt output (GPIO_INT, ESP32-S3 GPIO39). The TCA9555 pulls INT low when an input
      changes. INT is open-drain and has no pull-up on the Shield, so the ESP32-S3 internal pull-up is used.
      Reading the TCA9555 Input Port registers clears the interrupt. The example waits for INT to go low
      before reading the buttons, and also polls the buttons once per second as a fallback. The log
      shows whether each change was detected by INT or by the poll
    * The e-Paper display graphics: line() and circle(), drawn and then erased with COLOR_OFF,
      using partial updates

  This example:
    * Drives EXT_CS_1, EXT_CS_2 and SD_CS high (deselects the other devices on the shared SPI bus)
    * Drives VP_EN high (enables the 3.3V_P peripheral power zone - which powers the e-Paper display)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G, RGB_B and BUZZER are outputs
      (all driven low) and all other expander pins (including the Nav Switch) are inputs
    * Clears the e-Paper display with a full update. All later updates are partial updates
    * When a button is pressed, draws its graphic on the display:
        * CENTER : a circle outline (radius 5 pixels) in the center of the display
        * LEFT, UP, RIGHT, DOWN : an arrow outline, pointing in that direction, arranged around the circle
    * When the button is released, erases the graphic by drawing it again with COLOR_OFF
    * Places the e-Paper display into deep sleep after each update. The next update wakes it automatically

  Each arrow is drawn with line() as a single outline: an equilateral triangle head (side 10 pixels)
  joined to a rectangular shaft (10 x 5 pixels). With whole pixels, the triangle is 10 pixels wide and
  9 pixels tall (10 x sin(60) = 8.7).

  Uses the sparkfun/sparkfun_ssd168x_library and espressif/esp_io_expander_tca95xx_16bit components
  (see main/idf_component.yml).

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_io_expander_tca95xx_16bit.h"

#include "SparkFun_SSD168x_Library.h"

static const char *TAG = "Example05_NavSwitch";

// ESP32-S3 GPIO connections
#define PIN_EXT_CS_1 GPIO_NUM_1  // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
#define PIN_EXT_CS_2 GPIO_NUM_2  // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
#define PIN_VP_EN GPIO_NUM_4     // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
#define PIN_EP_BUSY GPIO_NUM_5   // e-Paper BUSY
#define PIN_EP_RES GPIO_NUM_6    // e-Paper RES# (reset)
#define PIN_EP_DC GPIO_NUM_7     // e-Paper D/C# (data / command)
#define PIN_I2C_SDA GPIO_NUM_8   // SDA
#define PIN_I2C_SCL GPIO_NUM_9   // SCL
#define PIN_SD_CS GPIO_NUM_10    // microSD CS# - shares the SPI bus
#define PIN_SPI_PICO GPIO_NUM_11 // SPI PICO (MOSI)
#define PIN_SPI_SCLK GPIO_NUM_12 // SPI SCLK
#define PIN_SPI_POCI GPIO_NUM_13 // SPI POCI (MISO) - used by the microSD card
#define PIN_EP_CS GPIO_NUM_15    // e-Paper CS# (chip select)
#define PIN_GPIO_INT GPIO_NUM_39 // TCA9555 INT - open-drain, active low. No pull-up on the Shield: use the internal pull-up

#define SHARED_SPI_HOST SPI2_HOST // The e-Paper display and microSD card share this SPI bus

// TCA9555 port expander - A2, A1 and A0 are tied to GND
#define TCA9555_ADDRESS 0x20

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
#define EXP_LEFT 0    // P00 - Nav Switch LEFT   (low when pressed)
#define EXP_DOWN 1    // P01 - Nav Switch DOWN   (low when pressed)
#define EXP_CENTER 2  // P02 - Nav Switch CENTER (low when pressed)
#define EXP_RIGHT 3   // P03 - Nav Switch RIGHT  (low when pressed)
#define EXP_UP 4      // P04 - Nav Switch UP     (low when pressed)
#define EXP_BUZZER 8  // P10
#define EXP_RGB_B 11  // P13
#define EXP_RGB_R 12  // P14
#define EXP_RGB_G 13  // P15
#define EXP_OUTPUTS ((1UL << EXP_BUZZER) | (1UL << EXP_RGB_R) | (1UL << EXP_RGB_G) | (1UL << EXP_RGB_B))
#define EXP_ALL_PINS 0xFFFFUL

#define DEBOUNCE_MS 20            // Wait this long after a change before reading the buttons
#define POLL_INTERVAL_MS 1000     // Fallback: read the buttons this often even if INT stays high
#define DISPLAY_TIMEOUT_MS 10000  // Maximum time to wait for an e-Paper update

// The graphics
#define CIRCLE_RADIUS 5  // CENTER circle radius
#define ARROW_GAP 5      // Gap between the circle and the tail of each arrow
#define ARROW_LENGTH 19  // Triangle height (9) + shaft length (10)

// Each button: its name, TCA9555 pin, and the direction its arrow points (dx, dy). CENTER has no arrow
typedef struct
{
    const char *name;
    uint8_t expander_pin;
    int8_t dx;
    int8_t dy;
} nav_button_t;

static const nav_button_t nav_buttons[] = {
    {"LEFT", EXP_LEFT, -1, 0},
    {"DOWN", EXP_DOWN, 0, 1},
    {"CENTER", EXP_CENTER, 0, 0},
    {"RIGHT", EXP_RIGHT, 1, 0},
    {"UP", EXP_UP, 0, -1},
};
#define NUM_NAV_BUTTONS (sizeof(nav_buttons) / sizeof(nav_buttons[0]))

// The arrow outline, for an arrow pointing up with its tip at (0, 0).
// u is the distance back from the tip (along the arrow). v is the distance across the arrow.
//   Tip -> head right corner -> shaft right -> tail right -> tail left -> shaft left -> head left -> (back to the tip)
typedef struct
{
    int8_t u;
    int8_t v;
} arrow_point_t;

static const arrow_point_t arrow_outline[] = {
    {0, 0},   // Tip
    {9, 5},   // Head corner. The head is 10 pixels wide (v = -5 to +5) and 9 pixels tall
    {9, 2},   // Shaft meets the head. The shaft is 5 pixels wide (v = -2 to +2)
    {19, 2},  // Tail corner. The shaft is 10 pixels long (u = 9 to 19)
    {19, -2}, // Tail corner
    {9, -2},  // Shaft meets the head
    {9, -5},  // Head corner
};
#define NUM_ARROW_POINTS (sizeof(arrow_outline) / sizeof(arrow_outline[0]))

static SSD1680SPI184x88Rotated ePaper;
static esp_io_expander_handle_t expander = NULL;

static void delay_ms(uint32_t ms)
{
    TickType_t ticks = pdMS_TO_TICKS(ms);
    vTaskDelay(ticks > 0 ? ticks : 1);
}

static unsigned long millis_now(void)
{
    return (unsigned long)(esp_timer_get_time() / 1000ULL);
}

// Configure a GPIO as an output and drive it high
static void pin_output_high(gpio_num_t pin)
{
    gpio_reset_pin(pin);
    gpio_set_level(pin, 1);
    gpio_set_direction(pin, GPIO_MODE_OUTPUT);
    gpio_set_level(pin, 1);
}

// TCA9555: RGB_R, RGB_G, RGB_B and BUZZER outputs, driven low. All other pins (including the Nav Switch) inputs
static bool configure_expander(void)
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

    if (i2c_master_probe(i2c_bus, TCA9555_ADDRESS, 100) != ESP_OK)
        return false;

    // Creating the handle resets the expander registers to their defaults:
    // all pins are inputs and the Output Port registers are 0xFFFF
    ESP_ERROR_CHECK(esp_io_expander_new_i2c_tca95xx_16bit(i2c_bus, TCA9555_ADDRESS, &expander));
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_ALL_PINS & ~EXP_OUTPUTS, IO_EXPANDER_INPUT));
    // The component only allows the level to be set on output pins,
    // so the buzzer may click and the LED flash briefly here
    ESP_ERROR_CHECK(esp_io_expander_set_dir(expander, EXP_OUTPUTS, IO_EXPANDER_OUTPUT));
    ESP_ERROR_CHECK(esp_io_expander_set_level(expander, EXP_OUTPUTS, 0));
    return true;
}

// Draw (COLOR_ON) or erase (COLOR_OFF) the graphic for one button
static void draw_button(const nav_button_t *button, uint8_t color)
{
    const int center_x = ePaper.getWidth() / 2;  // 92
    const int center_y = ePaper.getHeight() / 2; // 44

    if ((button->dx == 0) && (button->dy == 0))
    {
        // CENTER: a circle outline in the center of the display
        ePaper.circle(center_x, center_y, CIRCLE_RADIUS, color);
        return;
    }

    // Arrow: the tip is ARROW_LENGTH beyond the tail, which is ARROW_GAP beyond the circle
    const int tip_distance = CIRCLE_RADIUS + ARROW_GAP + ARROW_LENGTH;
    const int tip_x = center_x + (button->dx * tip_distance);
    const int tip_y = center_y + (button->dy * tip_distance);

    // Rotate the outline to point in direction (dx, dy):
    //   "back from the tip" (u) is the direction (-dx, -dy)
    //   "across the arrow" (v) is the direction (|dy|, |dx|)
    for (size_t i = 0; i < NUM_ARROW_POINTS; i++)
    {
        const arrow_point_t *p0 = &arrow_outline[i];
        const arrow_point_t *p1 = &arrow_outline[(i + 1) % NUM_ARROW_POINTS]; // Close the outline back to the tip

        int x0 = tip_x - (button->dx * p0->u) + (abs(button->dy) * p0->v);
        int y0 = tip_y - (button->dy * p0->u) + (abs(button->dx) * p0->v);
        int x1 = tip_x - (button->dx * p1->u) + (abs(button->dy) * p1->v);
        int y1 = tip_y - (button->dy * p1->u) + (abs(button->dx) * p1->v);

        ePaper.line(x0, y0, x1, y1, color);
    }
}

// Wait for the e-Paper update to finish. Returns false on timeout
static bool wait_for_display(void)
{
    unsigned long start = millis_now();
    while (ePaper.isBusy())
    {
        if ((millis_now() - start) > DISPLAY_TIMEOUT_MS)
            return false;
        delay_ms(10);
    }
    return true;
}

// Read the Nav Switch. Returns a bit mask of the pressed buttons: bit n is set if nav_buttons[n] is pressed.
// Reading the Input Port registers also clears the TCA9555 interrupt (INT goes high again)
static bool read_nav_switch(uint8_t *pressed)
{
    uint32_t inputs = 0;
    if (esp_io_expander_get_level(expander, EXP_ALL_PINS, &inputs) != ESP_OK) // Reads both ports - so a change on either clears INT
        return false;

    uint8_t mask = 0;
    for (size_t i = 0; i < NUM_NAV_BUTTONS; i++)
    {
        if ((inputs & (1UL << nav_buttons[i].expander_pin)) == 0) // Low = pressed
            mask |= 1 << i;
    }
    *pressed = mask;
    return true;
}

extern "C" void app_main(void)
{
    // Give the native USB serial port time to (re)connect, so the console does not miss the first messages
    delay_ms(1000);
    ESP_LOGI(TAG, "SparkFun RockBLOCK 9604 Shield - Example05_NavSwitch");

    // Deselect all of the devices on the shared SPI bus
    pin_output_high(PIN_EXT_CS_1);
    pin_output_high(PIN_EXT_CS_2);
    pin_output_high(PIN_SD_CS);
    pin_output_high(PIN_EP_CS);

    // TCA9555 INT: open-drain, active low, no pull-up on the Shield
    gpio_reset_pin(PIN_GPIO_INT);
    gpio_set_direction(PIN_GPIO_INT, GPIO_MODE_INPUT);
    gpio_set_pull_mode(PIN_GPIO_INT, GPIO_PULLUP_ONLY);

    // Enable peripheral power - the e-Paper display is powered by 3.3V_P
    pin_output_high(PIN_VP_EN);
    delay_ms(100); // Let the power stabilize

    if (!configure_expander())
    {
        ESP_LOGE(TAG, "TCA9555 not detected. Please check the I2C connections. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "TCA9555 configured");

    // Initialize the shared SPI bus
    spi_bus_config_t spi_cfg = {};
    spi_cfg.mosi_io_num = PIN_SPI_PICO;
    spi_cfg.miso_io_num = PIN_SPI_POCI;
    spi_cfg.sclk_io_num = PIN_SPI_SCLK;
    spi_cfg.quadwp_io_num = -1;
    spi_cfg.quadhd_io_num = -1;
    spi_cfg.max_transfer_sz = 0; // Use the default
    ESP_ERROR_CHECK(spi_bus_initialize(SHARED_SPI_HOST, &spi_cfg, SPI_DMA_CH_AUTO));

    // Start the e-Paper display
    if (!ePaper.begin(SHARED_SPI_HOST, PIN_EP_CS, PIN_EP_DC, PIN_EP_RES, PIN_EP_BUSY))
    {
        ESP_LOGE(TAG, "e-Paper begin failed. Freezing...");
        while (1)
            delay_ms(1000);
    }
    ESP_LOGI(TAG, "e-Paper begin success");

    // Clear the display with a full update. This also sets the background for the partial updates
    ePaper.erase();
    ePaper.display();
    wait_for_display();
    ePaper.deepSleep();

    ESP_LOGI(TAG, "Press the Nav Switch buttons...");

    uint8_t shown = 0;                       // The buttons whose graphics are on the display
    unsigned long last_read = millis_now();  // When the buttons were last read

    while (1)
    {
        // Wait for the TCA9555 INT to go low (an input has changed), or for the fallback poll
        bool interrupt = (gpio_get_level(PIN_GPIO_INT) == 0);
        if (!interrupt && ((millis_now() - last_read) < POLL_INTERVAL_MS))
        {
            delay_ms(1);
            continue;
        }

        if (interrupt)
            delay_ms(DEBOUNCE_MS); // Let the button contacts settle

        uint8_t pressed;
        last_read = millis_now();
        if (!read_nav_switch(&pressed)) // This also clears INT
        {
            ESP_LOGW(TAG, "TCA9555 read failed");
            continue;
        }

        if (pressed == shown)
            continue; // Nothing has changed (e.g. contact bounce, or the fallback poll)

        // Draw the graphics for newly-pressed buttons. Erase the graphics for released buttons
        for (size_t i = 0; i < NUM_NAV_BUTTONS; i++)
        {
            uint8_t bit = 1 << i;
            if ((pressed & bit) && !(shown & bit))
                draw_button(&nav_buttons[i], COLOR_ON);
            else if (!(pressed & bit) && (shown & bit))
                draw_button(&nav_buttons[i], COLOR_OFF);
        }
        shown = pressed;

        // Log the button states
        char names[48] = "";
        for (size_t i = 0; i < NUM_NAV_BUTTONS; i++)
        {
            if (pressed & (1 << i))
            {
                strlcat(names, " ", sizeof(names));
                strlcat(names, nav_buttons[i].name, sizeof(names));
            }
        }
        ESP_LOGI(TAG, "%s : Pressed:%s", interrupt ? "INT " : "Poll", (pressed == 0) ? " none" : names);

        // Partial update, then deep sleep. (display() wakes the display from deep sleep automatically)
        unsigned long start_time = millis_now();
        ePaper.display(true);
        if (wait_for_display())
            ESP_LOGI(TAG, "Partial update took %lums", millis_now() - start_time);
        else
            ESP_LOGW(TAG, "Partial update timed out");
        ePaper.deepSleep();
    }
}
