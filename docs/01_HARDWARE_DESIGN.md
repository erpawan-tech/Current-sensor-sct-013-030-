# 01 - Hardware design (logic level)

This document explains how the current-measurement hardware works, from the wire carrying the load current to the number the ESP32-S3 ADC reads. Every value is either from a datasheet in [`docs/datasheet`](datasheet), from the board schematic, or calculated from those (marked *calc*).

---

## 1. Block diagram

![Wiring: three SCT-013-030 and the OLED on the ESP32-S3](images/wiring_esp32s3_sct_oled.png)

Three identical channels (R, Y, B). Each one has the same four parts:

```
  load wire  ->  SCT-013-030 clamp  ->  3.5 mm jack  ->  bias + protection front-end  ->  ESP32-S3 ADC pin
  (primary)      (CT + burden R,        (tip = signal,   (moves the AC signal into         (IO12 / IO13 / IO14)
                  gives 1 V at 30 A)     sleeve = bias)   the 0..3 V ADC window)
```

---

## 2. The sensor - YHDC SCT-013-030

### 2.1 How a current transformer works
The conductor that passes through the split core is the **primary** (one turn). The clamp holds a ferrite core with a **secondary** winding of many turns. An alternating current in the primary creates an alternating magnetic flux in the core, and the flux induces a secondary current that is the primary current divided by the turns ratio.

The SCT-013-**030** has a **burden (sampling) resistor inside** the clamp (datasheet wiring diagram "built-in with sampling resistance, voltage output type"). The secondary current flows through it, so the clamp delivers a **voltage** that is proportional to the primary current:

```
V_out (rms) = I_primary (rms) x (1 V / 30 A) = I_primary x 33.3 mV/A
```

Consequences:
- It measures **AC only** (a transformer cannot pass DC).
- There is **no electrical contact** with the load: galvanic isolation (dielectric strength 3.5 kV, 1 min).
- Clamp **one** conductor. Live and neutral of the same load carry opposite currents; clamped together they cancel and read about 0 A.
- The output is a floating AC voltage, centred on 0 V: it swings positive **and** negative.

### 2.2 Datasheet values ([SCT-013-030_datasheet.pdf](datasheet/SCT-013-030_datasheet.pdf))

| Parameter | Value |
|---|---|
| Rated input | 30 A rms |
| Maximum input | 60 A |
| Rated output | 1 V rms (at 30 A) |
| Accuracy | +/-1 % |
| Linearity | <= 0.2 % |
| Frequency range | 50 Hz - 1 kHz |
| Working voltage / dielectric strength | 660 V / 3.5 kV 50 Hz 1 min |
| Opening | 13 x 13 mm |
| Connector | 3.5 mm three-core plug, 1 m lead |
| Working temperature | -25 to +70 degC |

The datasheet characteristic curve is straight up to about 3 V output and flattens towards 3.4 V near 115 A (core saturation). This design uses it far below that region.

---

## 3. ESP32-S3 pin map

| Signal | ESP32-S3 pin | Function | Note |
|---|---|---|---|
| CT R | **IO12** | ADC2_CH1 | 12-bit, 12 dB attenuation |
| CT Y | **IO13** | ADC2_CH2 | 12-bit, 12 dB attenuation |
| CT B | **IO14** | ADC2_CH3 | 12-bit, 12 dB attenuation |
| OLED SDA | **IO1** | I2C data | 4.7 k pull-up to 3.3 V on the board |
| OLED SCL | **IO2** | I2C clock | 4.7 k pull-up to 3.3 V on the board |
| Console TX / RX | IO43 / IO44 | UART0 | 115200 8N1, USB-UART adapter |

Rules that follow from the chip:
- **ADC2 is shared with the Wi-Fi radio.** While Wi-Fi is on, ADC2 conversions can fail. This design keeps Wi-Fi **off**.
- IO35, IO36 and IO37 are used internally by the octal PSRAM of the N16R8 module and must not be used.
- All pin numbers are defined only in [`src/app_config.h`](../src/app_config.h).

---

## 4. The analog front-end (one channel)

![One channel circuit](images/sct_frontend_one_channel.png)

| Part (R / Y / B) | Value | Job |
|---|---|---|
| R8 / R9 / R13 | 12 k | upper half of the bias divider (3.3 V to the node) |
| R7 / R10 / R14 | 12 k | lower half of the bias divider (node to GND) |
| C7 / C3 / C6 | 10 uF | holds the bias node steady (AC ground for the CT) |
| R11 / R12 / R15 | 1 k | series resistor: limits clamp current into the pin |
| D5 / D2 / D3 | 3 V zener | clamps the ADC pin against over-voltage |
| D7 / D9 / D18 | SMAJ5.0CA | bidirectional TVS across tip-sleeve (surges, ESD on the cable) |
| Jack ring | - | not connected |

There is **no burden resistor on the board** (it is inside the clamp). Only voltage-output CTs (SCT-013-0xx with 1 V output) may be plugged in. A current-output CT such as the SCT-013-000 would have no burden and would produce dangerous open-circuit voltages.

### 4.1 Why a bias is needed
The ESP32-S3 ADC reads only positive voltages (about 0 to 3.1 V at 12 dB). The CT output swings negative for half of every cycle. The **sleeve** of the jack is therefore not tied to GND but to a **bias node at half of 3.3 V**:

```
V_bias = 3.3 V x 12 k / (12 k + 12 k) = 1.650 V           (calc)
V_pin(t) = V_bias + V_ct(t)                               (tip = sleeve + CT voltage)
```

The AC signal now rides on 1.65 V and stays inside the ADC window. The firmware measures the real DC level in every window (it is not assumed to be 1.650 V) and removes it before computing the RMS, so resistor tolerance does not change the reading.

### 4.2 Bias settling time
Thevenin resistance of the divider = 12 k || 12 k = 6 k. With 10 uF: tau = 6 k x 10 uF = **60 ms**; 5 tau = **300 ms** (calc). The firmware ignores the first **500 ms** after power-up (`SETTLING` flag).

### 4.3 Signal level at the ADC pin (calc)

| Load current (rms) | CT output (rms) | CT peak | Pin voltage min .. max |
|---|---|---|---|
| 0.6 A | 20 mV | +/-28 mV | 1.622 .. 1.678 V |
| 1 A | 33.3 mV | +/-47 mV | 1.603 .. 1.697 V |
| 5 A | 167 mV | +/-236 mV | 1.414 .. 1.886 V |
| 10 A | 333 mV | +/-471 mV | 1.179 .. 2.121 V |
| 24 A (design upper limit) | 800 mV | +/-1.131 V | 0.519 .. 2.781 V |
| 30 A (rated) | 1000 mV | +/-1.414 V | 0.236 .. 3.064 V (at the ADC limit) |

- **Upper limit 24 A.** At 30 A the waveform reaches the ADC limit and the 3 V zener starts to conduct (about 28.6 A). The firmware treats 24 A rms as the top of the undistorted range and flags `NEAR_LIMIT` / `CLIPPED` above it.
- **Resolution.** One ADC step is about 3100 mV / 4095 = 0.757 mV. 1 A rms = 33.3 mV rms = **about 44 steps rms**. The RMS is averaged over about 400 samples, so the usable resolution is much finer than one step. The practical lower limit is set by noise (measured noise floor 0.8-3.2 mV = 0.03-0.1 A, see the test report).

### 4.4 Protection - what happens in a fault (calc)
- **Over-current / surge on the cable:** the TVS (SMAJ5.0CA, 5 V stand-off) across tip-sleeve absorbs fast transients.
- **Pin over-voltage:** the 3 V zener clamps the pin; the 1 k resistor limits the current into the zener and into the ESP32 protection diodes.
- **Negative swing:** the zener is forward-biased below about -0.6 V, so the pin cannot be driven far below GND. Inside the rated range the pin never goes below 0.236 V.
- **CT unplugged (expected, not tested):** the tip is open, so the ADC pin is connected only to the zener (to GND) and reads near 0 V instead of the bias. The firmware flags this as `BIAS` (DC level outside 1400-1800 mV) and the display shows `--.--`, never a current.

### 4.5 Known hardware observation
With the CTs plugged in, the bias measured **1.503-1.511 V at no load instead of 1.650 V**, and it **drops a further 13-15 mV under a 3.5 A load** (1.493-1.498 V; see the test report, section 4). The suspected cause is leakage of the 3 V zener diodes, which pull the node down through the CT winding and the 1 k resistor; a leakage that rises with the positive signal peaks would also explain the load-dependent drop. This has not been verified. It does not change the RMS (the DC level is removed per window). Because of it the validity band starts at **1400 mV** instead of the 1500 mV first planned. Proposed fix for the next board revision: [06_HARDWARE_IMPROVEMENTS.md, HW-1](06_HARDWARE_IMPROVEMENTS.md).

---

## 5. OLED display hardware

| Item | Value | Source |
|---|---|---|
| Module | DM-OLED096-636, 0.96", 128 x 64, monochrome | [OLED datasheet](datasheet/DM-OLED096-636_OLED_datasheet.pdf) sec. 2 |
| Controller | SSD1315, I2C | sec. 2 |
| Module pins | 1 GND, 2 VCC_IN (2.8-5.5 V), 3 SCL, 4 SDA | sec. 3.2 |
| I2C address | 0x78 (8-bit) = **0x3C** (7-bit) | sec. 9 |
| Supply on this board | 3.3 V | schematic |
| Bus | SDA IO1, SCL IO2, 100 kHz | `app_config.h` |
| Pull-ups | 4.7 k on the main board; the module has its own 4.7 k (sec. 9), together about 2.35 k | schematic + datasheet |
| Reset | on-module RC reset (no RES pin on the header) | sec. 9 |

The power-up order required by the datasheet (sec. 8.1) is: display off -> initialisation -> clear the RAM -> wait 100 ms -> display on. The driver follows it (see [05_OLED_DISPLAY.md](05_OLED_DISPLAY.md)).

---

## 6. Serial console connection
UART0 is on the TX0 / RX0 header. Connect a 3.3 V USB-UART adapter (TX -> RX, RX -> TX, GND -> GND), 115200 baud, 8N1. The console is used for status, diagnostics and calibration ([03_CALIBRATION_MANUAL.md](03_CALIBRATION_MANUAL.md)).

---

## 7. Safety notes
- The CT is clamped around an insulated conductor; it never touches live copper. Opening the clamp on a live conductor is safe for this voltage-output type because the burden is built in.
- Work on mains wiring (fitting the clamp inside a distribution box, connecting test loads) must be done by a qualified person with the circuit isolated.
- Never plug a current-output CT (no built-in burden) into this board.
