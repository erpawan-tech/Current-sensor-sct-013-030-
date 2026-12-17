# 05 - OLED display

## 1. Module
DM-OLED096-636: 0.96", 128 x 64 monochrome OLED, controller **SSD1315**, I2C, 4-pin header (GND, VCC_IN 2.8-5.5 V, SCL, SDA), on-module reset circuit and 4.7 k pull-ups. Datasheet: [DM-OLED096-636_OLED_datasheet.pdf](datasheet/DM-OLED096-636_OLED_datasheet.pdf). Wiring: SDA -> IO1, SCL -> IO2, VCC -> 3.3 V, GND -> GND, 100 kHz, address **0x3C**.

## 2. Initialisation (`src/ssd1315.cpp`)
The command list is the datasheet's "Example application" (sec. 10), in the same order:

| Bytes | Meaning |
|---|---|
| `AE` | display off |
| `00`, `10` | column address low / high nibble = 0 |
| `40` | display start line 0 |
| `B0` | page 0 |
| `81 B0` | contrast 0xB0 |
| `A1` | segment remap (mirror columns) |
| `A4` | display follows RAM |
| `A6` | normal (not inverted) |
| `A8 3F` | multiplex 1/64 |
| `C8` | COM scan direction (remapped) |
| `D3 00` | display offset 0 |
| `D5 90` | clock divide / oscillator |
| `D9 22` | pre-charge period |
| `DA 12` | COM pins configuration |
| `DB 30` | VCOMH level |
| `8D 14` | internal charge pump on |

Then, following the power-up sequence of datasheet sec. 8.1: **clear all 8 pages -> wait 100 ms -> `AF` display on**.

I2C framing: each transfer starts with a control byte, `0x00` = commands follow, `0x40` = display data follows. A page is written as `B0|page, 00, 10` (commands) then 128 data bytes. This framing is the standard SSD1306/SSD1315 family convention; the module datasheet refers to the controller datasheet for the command table.

If the picture is mirrored or upside-down on a different mounting, change `A1` -> `A0` (columns) or `C8` -> `C0` (rows) in `kInitSeq`.

## 3. Screen layout
21 characters x 8 rows (5x7 font in a 6x8 cell):

```
SCT-013-030 CURRENT
                              
R   4.52 A  OK          <- calibrated value, 2 decimals
Y ~ 0.61 A  NCAL        <- '~' = gain not calibrated (datasheet 0.030 A/mV, indicative)
B  --.-- A  BIAS        <- no usable value; the reason on the right
                              
BIAS 1652 1650 1648     <- DC level at each ADC pin, mV (healthy 1400-1800)
F 50.0HZ  UP 1234S      <- frequency (from a channel with current), uptime in s
```
(The numbers above show the format only.)

| Right-hand tag | Meaning |
|---|---|
| `OK` | calibrated and valid |
| `NCAL` | value from the datasheet gain, not calibrated |
| `WAIT` | first 500 ms after power-up |
| `NOCT` | input flat (stuck) |
| `BIAS` | DC level out of band: CT unplugged or front-end fault |
| `CLIP` | signal at the ADC limit |
| `DIST` | sampling disturbed in that window |
| `HIGH` | near the top of the range (> ~24 A) |

Rules:
- Values below 0.05 A are shown as `0.00` (residual noise). The console keeps the real number.
- The OLED value is smoothed (EMA 30 %); the console values are not.
- A value outside 0-99.99 A or not finite is shown as `--.--`.

## 4. Behaviour when the display fails
- Not found at start-up: a warning on the console, re-try every 5 s.
- A write fails (unplugged, bus error): the display is marked absent and re-initialised after 5 s.
- Measurement and calibration never depend on the display.

## 5. Bench use
During the bench tests the OLED was used to read the currents directly while loads were switched on and off.
