/*
  SparkFun RockBLOCK 9604 Shield - Example05_NavSwitch

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  What this example tests:
    * The five button Nav Switch (SW5): LEFT, DOWN, CENTER, RIGHT and UP
      These are connected to the TCA9555 port expander P00 - P04. Each button connects its pin to GND
      when pressed. There are no external pull-ups: the TCA9555 internal 100k pull-ups hold the pins high,
      so a button reads LOW when it is pressed
    * The TCA9555 interrupt output (GPIO_INT, ESP32-S3 GPIO39). The TCA9555 pulls INT low when an input
      changes. INT is open-drain and has no pull-up on the Shield, so the ESP32-S3 internal pull-up is used.
      Reading the TCA9555 Input Port registers clears the interrupt. The example waits for INT to go low
      before reading the buttons, and also polls the buttons once per second as a fallback. The serial
      output shows whether each change was detected by INT or by the poll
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

  Requires:
    * SparkFun SSD168x Library v1.0.0 or later
      http://librarymanager/All#SparkFun_SSD168x_Library
    * SparkFun I2C Expander Arduino Library v1.0.3 or later (adds 16-bit PCA9555/TCA9555 support)
      http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port)
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)

  Open the Serial Monitor at 115200 baud to see the output.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <SPI.h>
#include <Wire.h>
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library
#include <SparkFun_SSD168x_Library.h>              // Click here to get the library: http://librarymanager/All#SparkFun_SSD168x_Library

// ESP32-S3 GPIO connections
const int EXT_CS_1 = 1;  // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2;  // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;     // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
const int EP_BUSY = 5;   // e-Paper BUSY
const int EP_RES = 6;    // e-Paper RES# (reset)
const int EP_DC = 7;     // e-Paper D/C# (data / command)
const int I2C_SDA = 8;   // SDA
const int I2C_SCL = 9;   // SCL
const int SD_CS = 10;    // microSD CS# - shares the SPI bus
const int SPI_PICO = 11; // SPI PICO (MOSI)
const int SPI_SCLK = 12; // SPI SCLK
const int SPI_POCI = 13; // SPI POCI (MISO) - used by the microSD card
const int EP_CS = 15;    // e-Paper CS# (chip select)
const int GPIO_INT = 39; // TCA9555 INT - open-drain, active low. No pull-up on the Shield: use the internal pull-up

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_LEFT = 0;   // P00 - Nav Switch LEFT   (low when pressed)
const uint8_t EXP_DOWN = 1;   // P01 - Nav Switch DOWN   (low when pressed)
const uint8_t EXP_CENTER = 2; // P02 - Nav Switch CENTER (low when pressed)
const uint8_t EXP_RIGHT = 3;  // P03 - Nav Switch RIGHT  (low when pressed)
const uint8_t EXP_UP = 4;     // P04 - Nav Switch UP     (low when pressed)
const uint8_t EXP_BUZZER = 8; // P10
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15
const uint8_t EXP_NUM_PINS = 16;

const unsigned long DEBOUNCE_MS = 20;         // Wait this long after a change before reading the buttons
const unsigned long POLL_INTERVAL_MS = 1000; // Fallback: read the buttons this often even if INT stays high
const unsigned long DISPLAY_TIMEOUT_MS = 10000; // Maximum time to wait for an e-Paper update

// The graphics
const uint8_t CIRCLE_RADIUS = 5;  // CENTER circle radius
const uint8_t ARROW_GAP = 5;      // Gap between the circle and the tail of each arrow
const uint8_t ARROW_LENGTH = 19;  // Triangle height (9) + shaft length (10)

// Each button: its name, TCA9555 pin, and the direction its arrow points (dx, dy). CENTER has no arrow
typedef struct
{
  const char *name;
  uint8_t expanderPin;
  int8_t dx;
  int8_t dy;
} navButton_t;

const navButton_t navButtons[] = {
    {"LEFT", EXP_LEFT, -1, 0},
    {"DOWN", EXP_DOWN, 0, 1},
    {"CENTER", EXP_CENTER, 0, 0},
    {"RIGHT", EXP_RIGHT, 1, 0},
    {"UP", EXP_UP, 0, -1},
};
const size_t numNavButtons = sizeof(navButtons) / sizeof(navButtons[0]);

// The arrow outline, for an arrow pointing up with its tip at (0, 0).
// u is the distance back from the tip (along the arrow). v is the distance across the arrow.
//   Tip -> head right corner -> shaft right -> tail right -> tail left -> shaft left -> head left -> (back to the tip)
typedef struct
{
  int8_t u;
  int8_t v;
} arrowPoint_t;

const arrowPoint_t arrowOutline[] = {
    {0, 0},   // Tip
    {9, 5},   // Head corner. The head is 10 pixels wide (v = -5 to +5) and 9 pixels tall
    {9, 2},   // Shaft meets the head. The shaft is 5 pixels wide (v = -2 to +2)
    {19, 2},  // Tail corner. The shaft is 10 pixels long (u = 9 to 19)
    {19, -2}, // Tail corner
    {9, -2},  // Shaft meets the head
    {9, -5},  // Head corner
};
const size_t numArrowPoints = sizeof(arrowOutline) / sizeof(arrowOutline[0]);

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

SSD1680SPI184x88Rotated ePaper;

// Configure a pin as an output and drive it high
void pinOutputHigh(int pin)
{
  pinMode(pin, OUTPUT);
  digitalWrite(pin, HIGH);
}

// Draw (COLOR_ON) or erase (COLOR_OFF) the graphic for one button
void drawButton(const navButton_t &button, uint8_t color)
{
  const int centerX = ePaper.getWidth() / 2;  // 92
  const int centerY = ePaper.getHeight() / 2; // 44

  if ((button.dx == 0) && (button.dy == 0))
  {
    // CENTER: a circle outline in the center of the display
    ePaper.circle(centerX, centerY, CIRCLE_RADIUS, color);
    return;
  }

  // Arrow: the tip is ARROW_LENGTH beyond the tail, which is ARROW_GAP beyond the circle
  const int tipDistance = CIRCLE_RADIUS + ARROW_GAP + ARROW_LENGTH;
  const int tipX = centerX + (button.dx * tipDistance);
  const int tipY = centerY + (button.dy * tipDistance);

  // Rotate the outline to point in direction (dx, dy):
  //   "back from the tip" (u) is the direction (-dx, -dy)
  //   "across the arrow" (v) is the direction (|dy|, |dx|)
  for (size_t i = 0; i < numArrowPoints; i++)
  {
    const arrowPoint_t &p0 = arrowOutline[i];
    const arrowPoint_t &p1 = arrowOutline[(i + 1) % numArrowPoints]; // Close the outline back to the tip

    int x0 = tipX - (button.dx * p0.u) + (abs(button.dy) * p0.v);
    int y0 = tipY - (button.dy * p0.u) + (abs(button.dx) * p0.v);
    int x1 = tipX - (button.dx * p1.u) + (abs(button.dy) * p1.v);
    int y1 = tipY - (button.dy * p1.u) + (abs(button.dx) * p1.v);

    ePaper.line(x0, y0, x1, y1, color);
  }
}

// Wait for the e-Paper update to finish. Returns false on timeout
bool waitForDisplay()
{
  unsigned long start = millis();
  while (ePaper.isBusy())
  {
    if ((millis() - start) > DISPLAY_TIMEOUT_MS)
      return false;
    delay(10);
  }
  return true;
}

// Read the Nav Switch. Returns a bit mask of the pressed buttons: bit n is set if navButtons[n] is pressed.
// Reading the Input Port registers also clears the TCA9555 interrupt (INT goes high again)
bool readNavSwitch(uint8_t *pressed)
{
  uint16_t inputs;
  if (io.read16(&inputs) != PCA95XX_ERROR_SUCCESS) // Read both ports - so a change on either clears INT
    return false;

  uint8_t mask = 0;
  for (size_t i = 0; i < numNavButtons; i++)
  {
    if ((inputs & (1 << navButtons[i].expanderPin)) == 0) // Low = pressed
      mask |= 1 << i;
  }
  *pressed = mask;
  return true;
}

void setup()
{
  // Deselect all of the devices on the shared SPI bus
  pinOutputHigh(EXT_CS_1);
  pinOutputHigh(EXT_CS_2);
  pinOutputHigh(SD_CS);
  pinOutputHigh(EP_CS);

  // TCA9555 INT: open-drain, active low, no pull-up on the Shield
  pinMode(GPIO_INT, INPUT_PULLUP);

  // Enable peripheral power - the e-Paper display is powered by 3.3V_P
  pinOutputHigh(VP_EN);
  delay(100); // Let the power stabilize

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example05_NavSwitch");

  // TCA9555: RGB_R, RGB_G, RGB_B and BUZZER outputs, driven low. All other pins inputs
  Wire.begin(I2C_SDA, I2C_SCL);
  if (io.begin(TCA9555_ADDRESS, Wire) == false)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  for (uint8_t pin = 0; pin < EXP_NUM_PINS; pin++)
  {
    if ((pin == EXP_BUZZER) || (pin == EXP_RGB_R) || (pin == EXP_RGB_G) || (pin == EXP_RGB_B))
    {
      io.digitalWrite(pin, LOW); // Set the level before making the pin an output
      io.pinMode(pin, OUTPUT);
    }
    else
      io.pinMode(pin, INPUT);
  }
  Serial.println("TCA9555 configured");

  // Start SPI and the e-Paper display
  SPI.begin(SPI_SCLK, SPI_POCI, SPI_PICO);
  if (ePaper.begin(EP_CS, EP_DC, EP_RES, EP_BUSY) == false)
  {
    Serial.println("e-Paper begin failed. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("e-Paper begin success");

  // Clear the display with a full update. This also sets the background for the partial updates
  ePaper.erase();
  ePaper.display();
  waitForDisplay();
  ePaper.deepSleep();

  Serial.println("Press the Nav Switch buttons...");
}

void loop()
{
  static uint8_t shown = 0;          // The buttons whose graphics are on the display
  static unsigned long lastRead = 0; // When the buttons were last read

  // Wait for the TCA9555 INT to go low (an input has changed), or for the fallback poll
  bool interrupt = (digitalRead(GPIO_INT) == LOW);
  if (!interrupt && ((millis() - lastRead) < POLL_INTERVAL_MS))
  {
    delay(1);
    return;
  }

  if (interrupt)
    delay(DEBOUNCE_MS); // Let the button contacts settle

  uint8_t pressed;
  lastRead = millis();
  if (!readNavSwitch(&pressed)) // This also clears INT
  {
    Serial.println("TCA9555 read failed");
    return;
  }

  if (pressed == shown)
    return; // Nothing has changed (e.g. contact bounce, or the fallback poll)

  // Draw the graphics for newly-pressed buttons. Erase the graphics for released buttons
  for (size_t i = 0; i < numNavButtons; i++)
  {
    uint8_t bit = 1 << i;
    if ((pressed & bit) && !(shown & bit))
      drawButton(navButtons[i], COLOR_ON);
    else if (!(pressed & bit) && (shown & bit))
      drawButton(navButtons[i], COLOR_OFF);
  }
  shown = pressed;

  // Print the button states
  Serial.printf("%s : Pressed:", interrupt ? "INT " : "Poll");
  if (pressed == 0)
    Serial.print(" none");
  for (size_t i = 0; i < numNavButtons; i++)
  {
    if (pressed & (1 << i))
      Serial.printf(" %s", navButtons[i].name);
  }
  Serial.println();

  // Partial update, then deep sleep. (display() wakes the display from deep sleep automatically)
  unsigned long startTime = millis();
  ePaper.display(true);
  if (waitForDisplay())
    Serial.printf("Partial update took %lums\r\n", millis() - startTime);
  else
    Serial.println("Partial update timed out");
  ePaper.deepSleep();
}
