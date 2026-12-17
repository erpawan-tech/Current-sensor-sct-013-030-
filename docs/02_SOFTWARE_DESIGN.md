# 02 - Software design (logic level)

This document explains, step by step, how the firmware turns ADC codes into amps. Framework: **ESP-IDF 5.3 + FreeRTOS** (PlatformIO `espressif32@6.9.0`), C++ without dynamic memory after start-up.

---

## 1. Tasks and data flow

```mermaid
flowchart LR
    T[gptimer ISR<br/>every 500 us] -- notify --> S[sampler task<br/>core 1, prio 20<br/>reads R, Y, B]
    S -- full window<br/>440 rows --> Q[(queue)]
    Q --> M[measurement task<br/>core 1, prio 16<br/>DSP + calibration]
    M --> SN[(snapshot<br/>spinlock)]
    SN --> O[OLED task<br/>core 0, prio 5<br/>refresh 500 ms]
    SN --> C[console task<br/>core 0, prio 4<br/>UART0 commands]
    C -- cal zero / cal gain --> M
    C -- store --> N[(NVS flash<br/>record + CRC)]
    N -- load at boot --> M
```

| Task | Core | Priority | Period | Job |
|---|---|---|---|---|
| `sampler` | 1 | 20 | 500 us (timer) | 3 ADC conversions per tick, fills the window buffers |
| `meas` | 1 | 16 | one window (220 ms) | RMS, frequency, flags, amps, calibration captures |
| `oled` | 0 | 5 | 500 ms | draws the screen; re-tries if the display is missing |
| `console` | 0 | 4 | 50 ms poll | commands, calibration, periodic log |

The real-time work (sampling and processing) runs alone on core 1. The display and the console run on core 0, so a slow I2C transfer or a person typing can never delay sampling.

---

## 2. Sampling (`src/adc_sampler.cpp`)

1. A **gptimer** (1 MHz resolution) fires every **500 us** = **2000 samples/s per channel** (40 samples per 50 Hz cycle; Nyquist 1 kHz, the top of the CT's frequency range).
2. The ISR does nothing but `vTaskNotifyGiveFromISR()` to the sampler task.
3. The sampler task reads R, Y, B with `adc_oneshot_read()` (12 dB, 12 bit) and stores the three raw codes in one row of the current buffer.
4. If the task finds **more than one** pending notification, a tick was missed; if a conversion fails, the window is marked `disturbed`. Neither is hidden: they appear as the `DIST` flag and in `diag`.
5. After **440 rows** (= 11 cycles at 50 Hz = 220 ms) the buffer index is posted to a queue and the sampler switches to the second buffer (**double buffering**). The sampler never waits for the measurement task. If the consumer still holds the other buffer, the window is dropped and counted (`dropped_win`).
6. Timing statistics (period min/max, conversion time avg/max, missed ticks) are kept and printed by `diag`.

**Inter-channel skew:** R, Y and B are read one after another, about 30 us apart (calc; measured by `diag`). For RMS this does not matter.

---

## 3. Processing one channel (`src/measurement.cpp`, `src/sct_dsp.cpp`)

For each of the three channels in a window:

### Step 1 - ADC code to millivolts (stage 1)
At start-up the chip's **factory eFuse calibration** (`adc_cali_create_scheme_curve_fitting`) is evaluated once for all 4096 codes and stored in a table. Each sample then costs one table lookup:
```
mV_pin = LUT[raw]
```
If the chip has no eFuse data, a nominal straight line is used and `diag` reports `eFuse ADC cal: NO`.

### Step 2 - DC level
```
mean = (1/N) x sum(mV_pin)            over all 440 samples
```
This is the real bias at the pin (about 1.5-1.65 V). It is the reference for the zero crossings and is reported as `bias_mV`.

### Step 3 - Whole mains cycles
An RMS over a partial cycle is wrong, and mains is never exactly 50.000 Hz. So the code finds the **rising crossings of the mean**:
- *Hysteresis* (20 mV band): a crossing counts only after the signal was below `mean - 10 mV` and then rises above `mean + 10 mV`, so noise cannot create false crossings.
- *Interpolation*: the exact crossing point between the two samples that straddle the mean is computed linearly, giving the crossing time to a fraction of a sample.
- From N crossings: `cycles = N - 1`, `freq = cycles x 2000 / (last - first)`.
- The RMS then uses only the samples **between the first and the last crossing**: an exact whole number of cycles (normally 10).
- If fewer than 3 crossings are found (no current, or a current below about 0.25 A, where the 10 mV peak is smaller than half the hysteresis band; calc), the full 440-sample window is used and `NO_FREQ` is set. 440 samples are exactly 11 cycles at 50.0 Hz, so the error stays small near 50 Hz.

### Step 4 - AC RMS
```
rms_pin = sqrt( (1/n) x sum( (mV_pin - mean)^2 ) )        over the whole-cycle span
```
The mean is subtracted first, so the DC bias never enters the RMS.

### Step 5 - Front-end ratio (stage 2)
```
rms_ct = rms_pin / FE_RATIO_CURRENT      (= 1.0: the CT tip reaches the pin through 1 k with no divider)
```
Kept as its own stage so that a board with a divider only changes one constant.

### Step 6 - Noise removal and gain (stage 3)
```
signal_mV = sqrt( max(rms_ct^2 - noise_mV^2, 0) )
amps      = gain_A_per_mV x signal_mV
```
- `noise_mV` is the channel's own noise floor, measured with `cal zero`. Independent noise adds in **power**, not amplitude, so it is removed in quadrature. With 2.6 mV of noise on a 150 mV signal the effect is 0.015 %; it matters only near zero current.
- `gain` comes from `cal gain` (reference clamp meter). Until then the datasheet value **0.030 A/mV** (30 A / 1000 mV) is used and the value is marked **not calibrated** (`NCAL`, `~` on the OLED).

**Worked example (illustration, not a measurement):** 5.00 A load -> CT 166.7 mV rms -> pin 166.7 mV rms -> ratio 1.0 -> 166.7 mV; noise 2.62 mV -> sqrt(166.7^2 - 2.62^2) = 166.68 mV; x 0.0300 A/mV = **5.00 A**.

### Step 7 - Flags and validity

| Flag | Short text | Raised when | Meaning |
|---|---|---|---|
| `SETTLING` | WAIT | window ended < 500 ms after boot | bias capacitor still charging |
| `FLAT` | NOCT | every sample identical | input stuck |
| `BIAS_BAD` | BIAS | DC level outside 1400-1800 mV | CT unplugged or front-end fault |
| `CLIPPED` | CLIP | a sample >= 3050 mV, or raw code 0 or 4095 | RMS not trustworthy |
| `DISTURBED` | DIST | missed tick or ADC error in the window | timing not uniform |
| `NEAR_LIMIT` | HIGH | a sample >= 2900 mV | close to the end of the ADC range (> ~24 A) |
| `NO_FREQ` | - | no whole cycle found | normal at zero / very small current |
| `NOT_CAL` | NCAL | no gain calibration stored | indicative value (datasheet gain) |

```
valid = calibrated AND NOT (CLIPPED OR FLAT OR BIAS_BAD)
```

### Step 8 - Display filter
The OLED shows an exponential moving average: `disp = disp + 0.30 x (amps - disp)` (time constant about 0.6 s). The serial `status`, `log` and calibration always use the **unfiltered** value of the latest window.

---

## 4. Calibration logic (`src/calibration.cpp`)

The procedure for the operator is in [03_CALIBRATION_MANUAL.md](03_CALIBRATION_MANUAL.md). The logic:

**Capture.** A command starts a capture on one channel. The measurement task adds the next **10 usable windows** (about 2.2 s); windows marked `SETTLING` or `DISTURBED` are skipped. It records the sum, minimum and maximum of `rms_ct`, and whether any window was clipped, had a bad bias or no valid frequency. Timeout 8 s.

**Noise floor (`cal zero`).**
```
noise = mean(rms_ct over 10 windows)
refused if noise > 7.5 mV            (a real current is flowing)
refused if spread > 50 % and noise > 1 mV
```

**Gain (`cal gain <ch> <amps>`).**
```
gain = I_reference / mean(rms_ct over 10 windows)
```
Refused, with the reason printed, if:

| Check | Limit | Why |
|---|---|---|
| reference range | 2.5 - 24 A | below 2.5 A the signal is < 110 ADC steps; above 24 A it nears the ADC limit |
| signal size | >= 76 mV rms | 100 ADC steps minimum |
| clipping | none | a clipped RMS is wrong |
| bias | 1400 - 1800 mV in every window | front-end fault |
| frequency | 47.5 - 52.5 Hz in every window | must be a clean mains waveform |
| stability | (max - min) / mean <= 2 % | the load or the mains was changing |
| result | within +/-10 % of 0.030 A/mV | detects a wrong CT model (SCT-013-020 = -33 %, -050 = +67 %) or a wiring fault |

**Storage.** One record in the ESP32 NVS partition (namespace `sctcal`): magic, version, three channels {status, gain, noise, reference, measured mV}, **CRC-16/CCITT-FALSE**. Writing: build the candidate record -> write -> commit -> **read back and compare** -> only then use it. On any failure the previous calibration stays active. At boot a record with a bad CRC, wrong version or out-of-limit values is ignored (all channels NOT calibrated) rather than half-used.

---

## 5. OLED logic (`src/oled_view.cpp`, `src/ssd1315.cpp`)
Every 500 ms the OLED task copies the snapshot, builds eight lines of text (21 characters each), renders them with a 5x7 font into a 1024-byte frame buffer and sends the 8 pages over I2C. If the display does not answer, it is retried every 5 s; measurement is never affected. Details: [05_OLED_DISPLAY.md](05_OLED_DISPLAY.md).

---

## 6. Console (`src/console.cpp`)

| Command | Action |
|---|---|
| `help` | list commands |
| `status` | amps, rms mV, bias mV, frequency, flags, calibration state |
| `diag` | raw code min/max, peaks, sample count, sampler timing (then resets min/max) |
| `log on` / `log off` | one line per second with the three currents |
| `cal show` | stored calibration of every channel |
| `cal zero <r\|y\|b>` | capture and store the noise floor |
| `cal gain <r\|y\|b> <amps>` | capture and store the gain against a reference reading |
| `cal clear <r\|y\|b>` | erase one channel's calibration |

---

## 7. Source map

| File | Content |
|---|---|
| `src/app_config.h` | every pin, rate, limit and constant |
| `src/main.cpp` | start-up order only |
| `src/adc_sampler.*` | ADC set-up, eFuse table, timer, sampler task, double buffer |
| `src/sct_dsp.*` | pure DSP: mean, zero crossings, statistics, noise removal |
| `src/measurement.*` | measurement task, flags, snapshot, calibration capture |
| `src/calibration.*` | calibration rules, NVS record, CRC |
| `src/ssd1315.*` | OLED controller driver |
| `src/oled_view.*` | screen layout, font, OLED task |
| `src/console.*` | UART console |

---

## 8. Design rules followed
- No `malloc`/`new` after start-up; all buffers are static (2 x 2.6 KB windows, 8 KB ADC table, 1 KB frame buffer).
- No blocking delay in the sampling path; the ISR only notifies.
- Constants live only in `app_config.h`.
- A value is never shown as calibrated when it is not; uncertainty is always visible (flags, `~`, `--.--`).
