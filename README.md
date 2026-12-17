# SCT-013-030 three-channel current monitor (ESP32-S3 + OLED)

Non-invasive AC current measurement on three conductors (R, Y, B) with YHDC **SCT-013-030** split-core current transformers, an **ESP32-S3-WROOM-1** and a 0.96" **SSD1315 OLED**. Whole-cycle true-RMS at 2 kHz, per-channel calibration against a reference clamp meter, stored in flash with CRC, and a serial console for diagnostics.

![Wiring diagram](docs/images/wiring_esp32s3_sct_oled.png)

---

## Features
- 3 channels, 2000 samples/s each, hardware-timer driven, double-buffered (sampling never waits for processing)
- True RMS over an **exact whole number of mains cycles** (zero-crossing detection with hysteresis and interpolation)
- DC bias measured and removed in every window; electronic noise floor removed in quadrature
- Three separate conversion stages: ESP32 eFuse ADC table -> front-end ratio -> per-channel calibration gain
- Calibration by console commands with strict acceptance checks (range, stability, frequency, clipping, CT-model plausibility)
- Validity flags per channel (`SETTLING`, `BIAS`, `CLIP`, `FLAT`, `DIST`, `HIGH`, `NCAL`), never a silent wrong value
- OLED: three currents, bias levels, frequency, uptime; uncalibrated values marked with `~`

## Hardware at a glance

| Signal | ESP32-S3 pin |
|---|---|
| SCT R | IO12 (ADC2_CH1) |
| SCT Y | IO13 (ADC2_CH2) |
| SCT B | IO14 (ADC2_CH3) |
| OLED SDA / SCL | IO1 / IO2 (I2C, 0x3C) |
| Console | UART0 TX0/RX0, 115200 8N1 |

Each CT plugs into a 3.5 mm jack: **sleeve = 1.65 V bias** (12 k / 12 k from 3.3 V + 10 uF), **tip -> 1 k -> ADC pin**, 3 V zener clamp and SMAJ5.0CA TVS. Range 0 - 24 A rms per channel (design limit, below the ADC limit at ~30 A).

![One channel](docs/images/sct_frontend_one_channel.png)

## Documentation

| Document | Content |
|---|---|
| [01 Hardware design](docs/01_HARDWARE_DESIGN.md) | CT physics, front-end circuit at logic level, signal levels, protection, pin map, OLED wiring |
| [02 Software design](docs/02_SOFTWARE_DESIGN.md) | tasks, sampling, DSP step by step with formulas, flags, calibration logic, storage |
| [03 Calibration manual](docs/03_CALIBRATION_MANUAL.md) | step-by-step calibration procedure, messages, record sheet |
| [04 Test and debug report](docs/04_TEST_AND_DEBUG_REPORT.md) | bench tests, findings, problems and resolutions, accuracy statement |
| [05 OLED display](docs/05_OLED_DISPLAY.md) | module, init sequence, screen layout, failure behaviour |
| [06 Hardware improvements](docs/06_HARDWARE_IMPROVEMENTS.md) | next-revision fixes from the bench findings: bias drop (clamp/bias), ADC-pin capacitor, range, installation |
| [SCT-013-030 datasheet](docs/datasheet/SCT-013-030_datasheet.pdf) | YHDC |
| [OLED datasheet](docs/datasheet/DM-OLED096-636_OLED_datasheet.pdf) | DM-OLED096-636 / SSD1315 |

## Build and flash
Requirements: [PlatformIO](https://platformio.org/) (ESP-IDF is installed automatically). ESP-IDF does not build in a path that contains spaces.

```bash
pio run -e sct_esp32s3                 # build
pio run -e sct_esp32s3 -t upload       # flash
pio device monitor -b 115200           # console
```

## Console commands

| Command | Action |
|---|---|
| `status` | amps, rms mV, bias mV, frequency, flags per channel |
| `diag` | raw ADC statistics and sampler timing |
| `log on` / `log off` | one line per second |
| `cal show` | stored calibration |
| `cal zero <r\|y\|b>` | store the noise floor (no current through the CT) |
| `cal gain <r\|y\|b> <amps>` | calibrate against a clamp-meter reading (2.5 - 24 A) |
| `cal clear <r\|y\|b>` | erase one channel's calibration |

## Repository layout
```
src/                 firmware (ESP-IDF, C++)
  app_config.h       all pins, limits and constants
  adc_sampler.*      timer + ADC sampling, eFuse table
  sct_dsp.*          RMS, zero crossings, statistics
  measurement.*      measurement task, flags, calibration capture
  calibration.*      calibration rules + flash storage (CRC)
  ssd1315.*, oled_view.*   OLED driver and screen
  console.*          serial console
docs/                design documents, manual, report, images, datasheets
platformio.ini, CMakeLists.txt, sdkconfig.defaults
```

## Status
| Item | State |
|---|---|
| Firmware build | passes (ESP-IDF 5.3, no warnings in project code) |
| Hardware chain (bias, noise, OLED) | tested on the bench |
| Load test 0.6 A on R, Y, B (no gain calibration) | board 0.60-0.63 A vs clamp meter 0.6 A ([test report](docs/04_TEST_AND_DEBUG_REPORT.md#6-test-4---load-tests)) |
| Load test 3.5 A on R, Y, B (no gain calibration) | board 3.50 / 3.54 / 3.53 A vs clamp meter 3.5 A; channels agree within 1.1 % |
| Stored gain calibration (`cal gain`) | pending |
| Accuracy over the full range | not yet demonstrated |

## Safety
The CT clamps around an insulated conductor and has a built-in burden resistor. Only plug in **voltage-output** CTs (1 V type). Mains wiring and test loads must be handled by a qualified person.

## Author
**erpawan-tech**

## License

[MIT](LICENSE) (c) 2026 Pawan Singh. The datasheets in `docs/datasheet/` are the property of their manufacturers (YHDC, DisplayModule) and are not covered by this license.
