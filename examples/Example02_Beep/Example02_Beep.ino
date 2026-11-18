/*
  SparkFun RockBLOCK 9604 Shield - Example02_Beep

  Written for the ESP32-S3 on the SparkFun RockBLOCK 9604 Shield.
  SparkFun Electronics, November 2026.

  This example:
    * Drives EXT_CS_1 and EXT_CS_2 high (deselects any external SPI devices)
    * Drives VP_EN high (enables the 3.3V_P peripheral power zone)
    * Configures the TCA9555 port expander so that RGB_R, RGB_G, RGB_B and BUZZER are outputs
      (all driven low initially) and all other expander pins are inputs
    * Bit-bangs the BUZZER pin over I2C to play a three note Doh-Ray-Me tune:
      0.5 seconds per note, followed by 3.5 seconds of silence. The 5 second cycle repeats forever

  The buzzer (BZ1) is a passive (magnetic) buzzer with no internal oscillator. It needs to be
  driven with a square wave at the frequency of the note. It is powered by the 3.3V_P peripheral
  rail, so VP_EN must be high. The low side of the buzzer is switched by an AO3404A N-channel
  MOSFET (Q2). The TCA9555 BUZZER pin drives the MOSFET gate.

  How the square wave is generated:
    * Each edge of the square wave is a single I2C write to the TCA9555 Output Port 1 register
      (register 0x03: P10 = BUZZER, P13 = RGB_B, P14 = RGB_R, P15 = RGB_G).
      Writing the register directly with Wire is much faster than the library digitalWrite,
      which does a read-modify-write
    * The edges are scheduled using micros(). The sketch waits until each edge is due before
      writing it. So the pitch is set by the schedule, not by the I2C write time - provided each
      write takes less than half a period
    * The sketch measures the I2C write time at startup and prints the achieved frequency of
      every note, so you can confirm the pitch
    * If a write finishes after the next edge was due, the edge is counted as "late" and the
      schedule is re-synchronised. Lots of late edges mean the note is too high to bit-bang

  Requires:
    * SparkFun I2C Expander Arduino Library v1.0.3 or later (adds 16-bit PCA9555/TCA9555 support)
      http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

  Arduino IDE settings:
    * Board: "ESP32S3 Dev Module" (espressif/arduino-esp32 v3.x)
    * USB CDC On Boot: "Enabled" (Serial is the native USB port)
    * Flash Size: "16MB", PSRAM: "OPI PSRAM" (ESP32-S3-WROOM-1U-N16R8)

  Open the Serial Monitor at 115200 baud to see the output.

  License: Please see LICENSE.md in the root of this repo for details.
*/

#include <Wire.h>
#include <SparkFun_I2C_Expander_Arduino_Library.h> // Click here to get the library: http://librarymanager/All#SparkFun_I2C_Expander_Arduino_Library

// ESP32-S3 GPIO connections
const int EXT_CS_1 = 1; // EXT_~{CS}_1 : JST SPI connector chip select 1 - active low
const int EXT_CS_2 = 2; // EXT_~{CS}_2 : JST SPI connector chip select 2 - active low
const int VP_EN = 4;    // VP_EN       : High enables the 3.3V_P peripheral power zone (10k pull-down)
const int I2C_SDA = 8;  // SDA
const int I2C_SCL = 9;  // SCL

const uint32_t I2C_CLOCK_HZ = 400000; // TCA9555 maximum

// TCA9555 port expander - A2, A1 and A0 are tied to GND
const uint8_t TCA9555_ADDRESS = 0x20;
const uint8_t TCA9555_REG_OUTPUT_PORT_1 = 0x03;

// TCA9555 pin numbers: Port 0 (P00-P07) are pins 0-7; Port 1 (P10-P17) are pins 8-15
const uint8_t EXP_BUZZER = 8; // P10
const uint8_t EXP_RGB_B = 11; // P13
const uint8_t EXP_RGB_R = 12; // P14
const uint8_t EXP_RGB_G = 13; // P15
const uint8_t EXP_NUM_PINS = 16;

// Bits in Output Port 1
const uint8_t PORT1_BUZZER_BIT = 1 << (EXP_BUZZER - 8);
const uint8_t PORT1_IDLE = 0x00; // BUZZER, RGB_R, RGB_G and RGB_B all low. (The other Port 1 pins are inputs - their output bits have no effect)

// The tune. C6, D6 and E6 are louder than C5-E5 on small magnetic buzzers.
// For a lower tune, use 523.25, 587.33 and 659.26 Hz (C5, D5, E5)
typedef struct
{
  const char *name;
  float frequencyHz;
} tuneNote_t;

const tuneNote_t tune[] = {
    {"Doh (C6)", 1046.50},
    {"Ray (D6)", 1174.66},
    {"Me  (E6)", 1318.51},
};
const size_t numNotes = sizeof(tune) / sizeof(tune[0]);

const unsigned long NOTE_MS = 500;   // Duration of each note
const unsigned long CYCLE_MS = 5000; // The whole cycle: 3 x 0.5 seconds of tune + 3.5 seconds of silence

const bool DEBUG_TIMING = true; // Print the timing of every note (during the silence)

SFE_PCA95XX io(PCA95XX_PCA9555); // The TCA9555 is register-compatible with the PCA9555

// Timing results for one note - printed after the tune, so the prints don't disturb the timing
typedef struct
{
  uint32_t halfPeriodUs;
  float achievedHz;
  uint32_t edges;
  uint32_t lateEdges;
  uint32_t writeErrors;
  uint32_t avgWriteUs;
  uint32_t maxWriteUs;
} noteStats_t;

noteStats_t stats[sizeof(tune) / sizeof(tune[0])];

// Write Output Port 1 directly - a single 3-byte I2C write (address, register, data)
bool writePort1(uint8_t value)
{
  Wire.beginTransmission(TCA9555_ADDRESS);
  Wire.write(TCA9555_REG_OUTPUT_PORT_1);
  Wire.write(value);
  return (Wire.endTransmission() == 0);
}

// Play one note by bit-banging the BUZZER pin for durationMs
void playNote(const tuneNote_t &note, unsigned long durationMs, noteStats_t &s)
{
  const uint32_t halfPeriodUs = (uint32_t)((500000.0f / note.frequencyHz) + 0.5f);
  const uint32_t durationUs = durationMs * 1000UL;

  uint32_t edges = 0;
  uint32_t lateEdges = 0;
  uint32_t writeErrors = 0;
  uint32_t totalWriteUs = 0;
  uint32_t maxWriteUs = 0;
  bool buzzerHigh = false;

  const uint32_t startUs = micros();
  uint32_t nextEdgeUs = startUs;

  while ((uint32_t)(micros() - startUs) < durationUs)
  {
    // Wait until the next edge is due
    while ((int32_t)(micros() - nextEdgeUs) < 0)
      ;

    buzzerHigh = !buzzerHigh;
    uint32_t writeStartUs = micros();
    if (!writePort1(buzzerHigh ? (PORT1_IDLE | PORT1_BUZZER_BIT) : PORT1_IDLE))
      writeErrors++;
    uint32_t writeUs = micros() - writeStartUs;

    edges++;
    totalWriteUs += writeUs;
    if (writeUs > maxWriteUs)
      maxWriteUs = writeUs;

    nextEdgeUs += halfPeriodUs;
    if ((int32_t)(micros() - nextEdgeUs) > 0) // Did we miss the next edge?
    {
      lateEdges++;
      nextEdgeUs = micros(); // Re-synchronise rather than trying to catch up
    }
  }
  const uint32_t elapsedUs = micros() - startUs;

  // Always finish with the buzzer off - don't leave DC flowing through the coil
  writePort1(PORT1_IDLE);

  s.halfPeriodUs = halfPeriodUs;
  s.achievedHz = (edges / 2.0f) / (elapsedUs / 1000000.0f);
  s.edges = edges;
  s.lateEdges = lateEdges;
  s.writeErrors = writeErrors;
  s.avgWriteUs = edges ? totalWriteUs / edges : 0;
  s.maxWriteUs = maxWriteUs;
}

// Measure the time taken by a single Output Port 1 write
void measureWriteTiming()
{
  const int numWrites = 200;
  uint32_t maxUs = 0;
  uint32_t startUs = micros();
  for (int i = 0; i < numWrites; i++)
  {
    uint32_t t0 = micros();
    writePort1(PORT1_IDLE);
    uint32_t dt = micros() - t0;
    if (dt > maxUs)
      maxUs = dt;
  }
  uint32_t avgUs = (micros() - startUs) / numWrites;
  Serial.printf("I2C clock %lu Hz : Output Port write time avg %lu us, max %lu us\r\n",
                (unsigned long)I2C_CLOCK_HZ, (unsigned long)avgUs, (unsigned long)maxUs);
  Serial.printf("Highest note that can be bit-banged reliably is approx. %lu Hz\r\n",
                (unsigned long)(500000UL / (maxUs ? maxUs : 1)));
}

void setup()
{
  // Deselect the external SPI devices
  pinMode(EXT_CS_1, OUTPUT);
  digitalWrite(EXT_CS_1, HIGH);
  pinMode(EXT_CS_2, OUTPUT);
  digitalWrite(EXT_CS_2, HIGH);

  // Enable peripheral power - the buzzer is powered by 3.3V_P
  pinMode(VP_EN, OUTPUT);
  digitalWrite(VP_EN, HIGH);

  Serial.begin(115200);
  delay(1000); // Give the native USB serial port time to enumerate
  Serial.println("SparkFun RockBLOCK 9604 Shield - Example02_Beep");

  Wire.begin(I2C_SDA, I2C_SCL);
  Wire.setClock(I2C_CLOCK_HZ);

  if (io.begin(TCA9555_ADDRESS, Wire) == false)
  {
    Serial.println("TCA9555 not detected. Please check the I2C connections. Freezing...");
    while (1)
      delay(1000);
  }
  Serial.println("TCA9555 detected");

  // Leave all other expander pins set to input
  for (uint8_t pin = 0; pin < EXP_NUM_PINS; pin++)
  {
    if ((pin != EXP_BUZZER) && (pin != EXP_RGB_R) && (pin != EXP_RGB_G) && (pin != EXP_RGB_B))
      io.pinMode(pin, INPUT);
  }

  // The TCA9555 Output Port registers power up as 0xFF (all high).
  // Set BUZZER and the RGB outputs low before changing the pins to outputs
  writePort1(PORT1_IDLE);
  io.pinMode(EXP_BUZZER, OUTPUT);
  io.pinMode(EXP_RGB_R, OUTPUT);
  io.pinMode(EXP_RGB_G, OUTPUT);
  io.pinMode(EXP_RGB_B, OUTPUT);

  measureWriteTiming();
}

void loop()
{
  unsigned long cycleStart = millis();

  for (size_t i = 0; i < numNotes; i++)
    playNote(tune[i], NOTE_MS, stats[i]);

  if (DEBUG_TIMING)
  {
    for (size_t i = 0; i < numNotes; i++)
    {
      Serial.printf("%s : target %7.2f Hz (half period %4lu us) : achieved %7.2f Hz : %4lu edges : I2C write avg %3lu us, max %3lu us : %lu late : %lu errors\r\n",
                    tune[i].name, tune[i].frequencyHz, (unsigned long)stats[i].halfPeriodUs, stats[i].achievedHz,
                    (unsigned long)stats[i].edges, (unsigned long)stats[i].avgWriteUs, (unsigned long)stats[i].maxWriteUs,
                    (unsigned long)stats[i].lateEdges, (unsigned long)stats[i].writeErrors);
    }
  }

  // Silence for the rest of the 5 second cycle
  while ((millis() - cycleStart) < CYCLE_MS)
    delay(1);
}
