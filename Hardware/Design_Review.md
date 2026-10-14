# SparkFun RockBLOCK 9604 Shield — Design Review (v01)

Reviewed: 2026-10-14, KiCad 10 files in this folder (schematic last saved 12:00, PCB last saved 10:24).
The schematic and PCB are in sync: every schematic label exists as a PCB net, and reference designators and values match.
A connectivity check of the PCB (tracks, vias and zone fills) found no unrouted nets.

Severity key: **High** = likely to stop the board meeting its goals or to damage parts. **Medium** = should fix before release. **Low** = improvement or tidy-up.

---

## 1. Will the board reach the sleep-current target?

**Short answer: yes, with margin, provided the firmware is right and a few back-power paths are closed.** In system sleep, only the SUPERVISOR zone and the shutdown currents of the switched parts remain. Estimated budget at 25 °C:

| Item | Estimate | Notes |
|---|---|---|
| RT9058-33 (U4) quiescent | ~2 µA | schematic value |
| MAX809T (U3) | ~1 µA | |
| STM32G030 in Stop mode with RTC on LSI | a few µA | check DS12991. Standby is lower but see 1.3 |
| LSM6DSOX wake-up configuration | 5 – 26 µA | 26 µA is the schematic note for 52 Hz low-power mode. Use the lowest ODR that still detects motion reliably |
| AP63357 (U6) shutdown, from VIN | ≤ 3 µA | schematic value |
| LM66200 (U11) with ~ON high | ~1 µA | check datasheet section 6.5 |
| D4 / D5, PCA9306 U7, I²C pull-ups (bus idle high) | < 1 µA | |
| **Total** | **~15 – 40 µA** | target < 100 µA |

The RT9058 is a linear regulator, so the input current is roughly the same as the 3.3 V load current whatever the input voltage. The figures above apply to both 12 V and 24 V barrel-jack supplies.

Wake-on-timer (RTC alarm) and wake-on-motion (IMU_INT1 → PA4 through EXTI) both work from Stop mode. The WAKE button resets the STM32 through NRST.

### 1.1 Things that could break the sleep budget, or the switch-off

- **High — BUCK_EN and PWR_~EN have no defined state while the STM32 is in reset, being programmed, or in Standby.** STM32G0 GPIOs come out of reset in analog (high-Z) mode, so the AP63357 EN pin and the LM66200 ~ON pin float during boot and while the SWD debugger holds the part in reset. If Standby mode is used, they float in sleep too.
  - Add a pull-down on BUCK_EN (100k – 1M to GND).
  - Add a pull-up on PWR_~EN (100k – 1M to the 3.3 V supervisor rail).
  - Neither resistor draws current in the sleep state. With both fitted, the power-off state is guaranteed by hardware, so Standby mode with RTC wake becomes a safe option.
- **Medium — Back-powering of the ESP32-S3 from always-on or externally powered sources.**
  - IMU_INT2 (IMU, always powered) goes straight to ESP32 IO38. If INT2 is enabled and push-pull while 3.3V_A is off, current flows into the unpowered ESP32 through its input clamp diodes. Disable INT2 (or set it to open-drain) before sleep.
  - RB_NET_AVAIL and RB_RI connect directly to IO40 / IO41, unlike the three UART lines, which are buffered. If the RockBLOCK is powered from its own USB-C while the Shield is off, these outputs can back-power 3.3V_A. Route them through 74CBTLV1G125s as well (or use a dual or quad part), or at least add 1k – 10k series resistors.
- **Medium — Back-powering of 3.3V_P while the ESP32 is awake and VP_EN is low.** POCI, PICO and SD_~CS have 10k pull-ups to 3.3V_P. ESP32 outputs driving these lines high, plus eP_~CS, eP_~RES, eP_D/~C, SCLK and EXT_~CS_x, will feed current into the unpowered microSD card, e-Paper and external SPI devices. Firmware must set all SPI and e-Paper pins low (or to inputs) before dropping VP_EN.
- **Low — RB_~CHG_EN has no pull resistor on the Shield.** It controls the three UART buffers and the RockBLOCK charge enable. When the ESP32 is off, the buffer state is set only by whatever the RockBLOCK does internally. Confirm the RockBLOCK's internal pull with Ground Control. If it is a pull-down, the U9 / U16 buffers will be enabled whenever the RockBLOCK is powered from its own USB, and the isolation will not work. A pull-up to RB_VIO on the Shield would make the default safe. Note that this also defaults charging to off.

### 1.2 Low-voltage detection does not do what the description says

**High.** The MAX809T monitors its own VCC, which is the regulated 3.3 V supervisor rail. That rail only falls below ~3.08 V when the *input* has fallen to roughly 3.1 V + LDO dropout + diode drop ≈ 3.8 – 4 V. By that point the AP63357 (3.8 V minimum VIN) has already dropped out and the RockBLOCK has lost power. The MAX809 therefore never protects a battery-powered installation. For example, a 12 V lead-acid battery would be drained to ~4 V before anything happens.

Recommendations:
- Monitor VIN directly. Either feed a high-impedance divider into a spare STM32 ADC pin (PA6 / PA7 are free) and switch it with a FET so it draws nothing between readings, or use a nano-power comparator / supervisor with an adjustable threshold on VIN (e.g. TPS3840 class, or an adjustable-threshold part) with hysteresis.
- Use the MAX809 output, or the STM32's own brown-out reset, only as a last-resort under-voltage lockout.
- Add a VUSB-sense input to the STM32 (divider from VUSB to a spare pin, drawing current only when USB is present). Then plugging in USB can wake the system for programming or charging, instead of the user having to press WAKE.

### 1.3 Other supervisor points

- **Low — No 32.768 kHz crystal.** PC14 / PC15 (labelled OSC_IN / OSC_OUT on the symbol) are unconnected, so the RTC must use the LSI. The LSI is only accurate to several percent, so a "wake every hour" schedule will drift by minutes per day. Add an optional LSE crystal footprint, or have the ESP32 periodically correct the interval using GNSS or NTP time.
- **Low — LM66200 ST output is unconnected.** Routing it to a spare STM32 pin would let firmware report whether the system is running from USB or from the barrel jack.
- **Low — No dedicated STM32 → ESP32 signal.** The ESP32 has to poll over I²C to learn the wake reason. That is fine, but a spare STM32 pin to an ESP32 GPIO (via a buffer, since the ESP32 domain is switched) would allow an "urgent" interrupt, e.g. low battery while awake.
- **Info** — On the TSSOP-20 G030, pin 1 (PB7) and pin 20 (PB6) are bonded together with other port pins. Configure the unused bonded pins as analog inputs in firmware.

---

## 2. Schematic — items that need improvement

### Power input

- **High — No reverse-polarity or transient protection on the barrel jack.** VIN goes directly to the AP63357 and the C10 / C11 ceramic capacitors. A reversed 2.1 / 5.5 mm plug will destroy U6. Hot-plugging a 24 – 30 V supply through a long cable onto ceramic-only input capacitance can ring well above the 32 V rating.
  - Add a P-FET (or ideal-diode controller) for reverse protection.
  - Add a TVS diode, sized against the AP63357 absolute maximum rating. With a 30 V maximum input there is very little headroom, so consider limiting the input specification to 24 V or using a higher-voltage buck.
  - Add a small electrolytic or polymer capacitor to damp the input LC.
- **Medium — Input range inconsistency.** The schematic says 7 – 30 V. The previous CLAUDE.md said 7 – 32 V. Choose one and use it on the silkscreen and in the documentation.
- **Medium — USB-only power budget.** The RockBLOCK alone can draw 470 mA. Add the ESP32-S3 Wi-Fi TX peaks (~350 mA), microSD writes and Qwiic loads, and the total can exceed the 500 mA a legacy USB-A port provides. CC1 / CC2 have 5.1k Rd, which is correct. The firmware could read the advertised Type-C current (CC voltage) through an ADC pin, or the documentation should recommend a 1.5 A Type-C source.

### ESP32-S3

- **Medium — IO14 (J2 "ADC") is an ADC2 channel.** On the ESP32-S3, ADC2 is shared with the Wi-Fi driver, so readings can fail while Wi-Fi is active. Move the ADC function to an ADC1 pin (IO1 – IO10), e.g. swap with eP_BUSY (IO5) or one of the EXT_~CS lines.
- **Low — EN RC network.** R21 is 10k and C28 is 0.1 µF. Espressif recommends 10k + 1 µF on CHIP_PU so the chip comes out of reset after the rail is stable. This matters here because 3.3V_A ramps whenever the LM66200 switches on.
- **Low — GPIO_~INT (TCA9555 open-drain INT → IO39) has no external pull-up.** The ESP32's internal pull-up (~45k) works but is weak. Add 10k to 3.3V_A.
- **Low — EXT_~CS_1, EXT_~CS_2 and eP_~CS have no pull-ups.** While the ESP32 is booting or in deep sleep these lines float, so an external SPI device or the e-Paper may be selected during microSD traffic. Add 10k pull-ups to 3.3V_P, as SD_~CS already has.
- **Info** — IO47 / IO48 run at 3.3 V on the N16R8 module. If the module is ever changed to a 1.8 V-flash variant ("R8V" / "R16V"), these pins (and J14) would become 1.8 V.

### RockBLOCK interface

- **Medium — 74CBTLV1G125 output-high level into the ESP32.** A CBT-type NMOS switch passes a high level only up to about VCC − 0.8 – 1 V. With VCC = RB_VIO = 3.3 V, the RockBLOCK RXDO and TXDO_GNSS signals arrive at the ESP32 at roughly 2.3 – 2.5 V. The ESP32-S3 VIH(min) is 0.75 × VDD = 2.475 V, so the margin is zero or negative. Either:
  - add 10k pull-ups to 3.3V_A on RXD1 and RXD2 (the ESP32 side), or
  - replace U9 / U16 with true buffers that support Ioff (e.g. 74LVC1G125 / 74AXP1T45).

  The TXDI direction (U2) is fine, because the RockBLOCK is LVTTL (VIH 2.0 V).
- **Low — Using RB_~CHG_EN as the buffer ~OE ties two unrelated functions together.** You cannot talk to the RockBLOCK without also enabling supercapacitor charging, or the other way round. A separate ESP32 GPIO for the buffer ~OE (IO3, IO45 and IO46 are strapping pins, so use TCA9555 P06) would decouple them.
- **Info** — The schematic sheet heading over J4 still reads "RockBLOCK 9603".
- **Info** — Each system wake power-cycles the RockBLOCK. Its supercapacitors recharge at the 470 mA input limit, and the 9604 must re-register. Budget the energy and seconds this costs per wake, since it will dominate the per-wake energy and not the sleep current.

### I²C

- **Medium — Too much pull-up strength on the main bus.** When both PCA9306s are enabled, the ESP32 bus sees R9 / R10 (2.2k), R11 / R12 (2.2k, through U7) and R13 / R14 (2.2k, through U15) in parallel, about 730 Ω. That needs ~4.5 mA to pull low, above the 3 mA Standard / Fast-mode limit. Every SparkFun Qwiic board plugged in adds another 2.2k. Slaves such as the TCA9555, MS8607 and LSM6DSOX only guarantee VOL ≤ 0.4 V at 3 mA. Use 4.7k – 10k for at least two of the three sets, or ship JP6 open.
- **Low — PCA9306 U7 is used with VREF1 = VREF2 = 3.3 V and EN driven separately from VREF2.** This works as an isolating switch: the high level passes up to ~VCC − Vth and the pull-ups do the rest. It is outside the "VREF1 ≤ VREF2 − 1 V" translation condition in the data sheet, so check on the bench that edge rates and high levels are acceptable at 400 kHz.

### Peripherals

- **Medium — External connector 5 V options defeat the isolation.** With JP9 set to 5V, J13 receives 5 V whenever the MAIN zone is on, not under VP_EN control. A 5 V-powered SPI device can also drive 5 V POCI into the ESP32, which is not 5 V tolerant. The same applies to JP8 / J12. Add a silkscreen warning that I/O stays at 3.3 V, or remove the 5V option from the SPI connector.
- **Low — Buzzer drive.** Check that BZ1 (COMP-08568) is a self-oscillating (active) buzzer. The TCA9555 cannot generate an audio-frequency PWM. If BZ1 is a magnetic transducer, drive Q2 from an ESP32 LEDC-capable GPIO instead.
- **Low — microSD DAT1 / DAT2 are unconnected.** The SD specification recommends pull-ups (10k – 100k) on unused data lines to avoid floating inputs inside the card.
- **Low — J1 e-Paper pinout.** Check the 18-pin assignment (VCOM, VGL, VSL, VGH, VSH1, NC, VDD, GND, VCI, SDA, SCL, CS, D/C, RES, BUSY, VSH2, RSE, GDR) and the connector contact orientation ("bottom contact") against the GDEM0097T61 specification. The panel data sheet was not available for this review.
- **Low — LSM6DSOX current note.** The 26 µA "low-power mode (52 Hz)" note is a quarter of the sleep budget. Use the ultra-low-power accelerometer mode at a lower ODR for wake-up detection, and update the note.

---

## 3. PCB layout and routing

Overall the layout is tidy. It has a solid GND plane on In1, a compact buck converter with many ground vias, dedicated test points for every rail, and an RF keep-out. The following points are worth addressing.

- **Medium — In2.Cu is a 3.3V_A plane cut by long VIN, VUSB, 5V, 3.3V and 3.3V_P traces.** Signals on B.Cu reference In2 (0.1 mm away in the KiCad stack-up). Wherever a B.Cu signal crosses one of these cuts, its return path is broken. This affects SCL / SDA and the SPI lines, which are routed partly on B.Cu.
  - Move the power traces on In2 to the board edges or keep them short, so the plane stays continuous under B.Cu signals, or
  - Move those power runs to F.Cu / B.Cu and keep In2 as an unbroken plane, or
  - Fill In2 with GND wherever 3.3V_A is not needed, and stitch it.
- **Medium — EGND (SMA J8 / U.FL J9 ground) is an isolated net.** Its only connection to GND is through the shield of the U.FL pigtail to the ESP32 module. The 50 Ω line itself has EGND on all four layers beneath it, so its impedance is fine. However, any ESD on the externally mounted antenna is returned through the thin pigtail into the module. If the isolation is intentional (e.g. to avoid an enclosure ground loop), document it and consider an ESD path. Otherwise tie EGND to GND with a net-tie and stitching vias.
- **Medium — Stack-up mismatch.** The impedance notes on the schematic use JLC7628 (0.2104 mm prepreg, Er 4.4), but the KiCad board setup defines 0.1 mm prepreg and Er 4.5. The trace widths (0.2776 mm differential pair / 0.2819 mm single-ended) are correct for JLC7628, so order that stack-up. Update the board setup to match, so that KiCad's impedance tools and future edits use the right numbers.
- **Low — USB route length.** D+ and D− run ~50 mm diagonally from J3 to the ESP32, with one via each, and a 1.8 mm length mismatch. The ESP32-S3 is Full Speed only (12 Mbit/s), so this is acceptable. If J3 or the module is ever moved, shortening the route would reduce EMI and ESD exposure.
- **Low — Narrow power traces in the 5V path.** The LM66200 inputs and output use 0.3 – 0.4 mm traces, with 0.18 mm necks into the RT9080s (U10 / U12). The switched 5V can carry ~1 A or more (RockBLOCK 470 mA + ESP32 + peripherals). Widen to ≥ 0.5 mm, or use copper pours, wherever space allows around U11 / U10 / U12.
- **Low — Small copper islands.** Several 0.1 mm² GND fill fragments exist on F.Cu and B.Cu. Set the zones' minimum island area (or "remove islands: always") so that no unconnected slivers are manufactured.
- **Low — Buck layout.** U6, its input capacitors (C11 0.1 µF adjacent, C10 10 µF ~4 mm away), the SW node and L3 are compact, and the FB divider is next to the FB pin. If you re-spin, move C10 (or an extra 10 µF 1206) right against the VIN / GND pins to shrink the hot loop further.
- **Info** — Minimum track 0.1778 mm, smallest via 0.56 / 0.30 mm. Both are within standard JLCPCB 4-layer capability.

---

## 4. Suggested priority list

1. Barrel jack reverse-polarity and TVS protection. Settle the input range (7 – 24/30 V).
2. Pull-down on BUCK_EN and pull-up on PWR_~EN.
3. Replace or augment the MAX809 low-voltage scheme with real VIN monitoring (plus VUSB sense).
4. Fix the UART RX high-level margin (pull-ups or true buffers). Isolate NET_AVAIL / RI. Define RB_~CHG_EN.
5. Rebalance the I²C pull-ups.
6. Move the ADC function off ADC2.
7. Clean up the In2 plane, decide on EGND, and fix the stack-up definition.
8. Low-priority items: EN capacitor, CS pull-ups, INT pull-up, DAT1 / DAT2 pull-ups, LSE footprint, LM66200 ST.
