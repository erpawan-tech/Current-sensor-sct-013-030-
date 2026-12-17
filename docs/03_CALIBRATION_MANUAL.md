# 03 - Calibration manual

Step-by-step procedure to calibrate the three SCT-013-030 channels against a reference clamp meter. Read [02_SOFTWARE_DESIGN.md, section 4](02_SOFTWARE_DESIGN.md#4-calibration-logic-srccalibrationcpp) for the logic behind each step.

---

## 1. What calibration does

Each channel converts the CT voltage to amps with
```
amps = gain x sqrt(rms_mV^2 - noise_mV^2)
```
Two numbers per channel are measured and stored in flash:

| Quantity | Command | Measured with | Typical value |
|---|---|---|---|
| **noise floor** (mV) | `cal zero` | no current through the CT | 0.8 - 3.2 mV |
| **gain** (A/mV) | `cal gain` | a steady load + reference clamp meter | close to 0.0300 (datasheet), accepted 0.0270 - 0.0330 |

Why it is needed: the CT has +/-1 % tolerance, the ESP32 ADC has its own gain error (about +/-50 mV over 0-2900 mV per the ESP32-S3 datasheet), and the 1 k series resistor forms a small divider with the ADC input. Calibration measures the **whole chain** at once, per channel.

---

## 2. Safety

- Mains work (opening a box, connecting a test load) only by a qualified person with the circuit isolated. The CT itself clamps around **insulated** wire and needs no contact.
- Use a resistive test load (heater, kettle, incandescent/halogen lamps). Do not leave a heater unattended.
- Never plug a current-output CT (without a built-in burden) into the board.

---

## 3. Equipment

| Item | Requirement |
|---|---|
| Reference clamp meter | true-RMS AC current, resolution 0.01 A, accuracy stated by the maker (write it on the record sheet) |
| Test load | **resistive, steady, 2.5-24 A**. Practical: a 1 kW load at 230 V = 4.35 A, 2 kW = 8.7 A |
| Load wire | single conductor accessible so both the SCT and the clamp meter can go around the **same** wire |
| PC | serial terminal (PlatformIO monitor, PuTTY, Tera Term), 115200 8N1, line ending CR or LF |
| USB-UART adapter | 3.3 V, on the TX0/RX0 header |

---

## 4. Procedure

### Step 0 - Flash and connect
```
pio run -e sct_esp32s3 -t upload
pio device monitor -b 115200
```
The console prints the command list and a `>` prompt.

### Step 1 - Power-up check (no CT on any wire)
Wait at least 1 s after reset, then type `status`.

Pass criteria for every channel:
- `bias_mV` between **1400 and 1800** (nominal 1650; measured 1503-1511 mV with the CT plugged in and no load, and 1493-1498 mV at 3.5 A, see test report section 4)
- flags show `OK` or `NCAL`, not `BIAS`, `NOCT`, `CLIP`, `DIST`
- `amps` close to 0 (a few hundredths)

If a channel shows `BIAS`: check that the CT plug is fully inserted and the jack wiring is right. Do not continue until all three pass.

Optional: `diag` shows the sampler timing; `missed` and `read_err` must be 0 and the period must stay near 500 us.

### Step 2 - Noise floor (zero), one channel at a time
The CT must be plugged in, clamp **closed**, and **not around any current-carrying wire**.
```
cal zero r
cal zero y
cal zero b
```
Each command captures 10 windows (about 2.2 s) and prints, for example (illustrative numbers):
```
capturing 10 windows on R ...
captured: mean 2.62 mV  min 2.40  max 2.85  clipped 0  bias_ok 1  freq_ok 0
OK: R noise floor 2.62 mV stored
```
(`freq_ok 0` is normal here: with no current there is no waveform to count.)

If refused with *"noise above 7.5 mV"*: a current is flowing or the clamp is near a strong field (transformer, motor). Move it and repeat.

### Step 3 - Gain, one channel at a time
1. Switch the test load **on** and wait until it is steady (a heater current drops by a few percent in the first minute while the element warms up: **wait 2-3 minutes**).
2. Put the **SCT** and the **clamp meter** around the **same single conductor** (L or N, not both).
3. The direction of the SCT on the wire does not matter (RMS), but the clamp must be **fully closed and latched**: a gap in the core reduces the output (bench: an unlatched clamp read 17 % low). The channel is set by the **jack** the plug is in (R/Y/B), not by the sensor: label the cables.
4. Read the clamp meter. Type the reading with the channel letter:
```
cal gain r 4.52
```
5. Read the meter again right after the capture. If it changed by more than about 1 %, repeat.

Example output (illustrative numbers, not a recorded result):
```
capturing 10 windows on R ...
captured: mean 150.37 mV  min 150.10  max 150.62  clipped 0  bias_ok 1  freq_ok 1
OK: R gain 0.030059 A/mV (datasheet 0.0300, deviation +0.20 %) stored
```
**Small load? Use turns.** If the load is below 2.5 A, pass the same wire **N times** through the SCT (N turns). The CT then sees N x the wire current. Measure the wire with the clamp meter (one pass through the meter only) and type **N x the meter reading** as the reference, e.g. 1.3 A wire, 3 turns -> `cal gain r 3.9`. Bench check (test report section 6): 2 turns gave 1.96 x the 1-turn signal. Remove the extra turns after calibration.

6. Move the SCT to the next channel's jack/wire (or use the Y and B CTs on the same wire) and repeat with `cal gain y <amps>`, `cal gain b <amps>`.

### Step 4 - Verification (independent point)
Calibration is only proven at the point where it was done. Check at least one **different** current:
1. Change the load (e.g. 1 kW -> 2 kW, or a smaller lamp load).
2. `log on` and compare each channel with the clamp meter for 30 s.
3. Record both readings. Accept if the difference is within your target (for example +/-2 % above 2.5 A). Below 1 A the relative error grows because the signal is only a few tens of ADC steps; record it but judge it in absolute terms (e.g. +/-0.05 A).

### Step 5 - Record and protect
- `cal show` and copy the output to the record sheet (section 6).
- Power-cycle the board and run `cal show` again: the values must be identical (stored in flash with CRC).

---

## 5. Messages and what to do

| Message | Cause | Action |
|---|---|---|
| `reference outside 2.5-24 A` | typed value too small/large | use a load in range |
| `signal too small (< 76 mV rms at the pin)` | load < ~2.3 A, or CT not around the wire | bigger load, check the clamp |
| `signal clipped at the ADC limit` | current > ~24 A or front-end fault | smaller load |
| `DC bias outside 1400-1800 mV` | CT plug loose, front-end fault | check the jack, run `status` |
| `frequency outside 47.5-52.5 Hz or not found` | distorted current (dimmer, SMPS, motor drive) | use a resistive load |
| `current not stable (> 2 % spread)` | load warming up, mains fluctuating | wait, use a steadier load |
| `gain not within +/-10 % of 0.030 A/mV` | wrong CT model, clamp open, L and N both clamped, wrong reference typed | check the CT label (must be 30A/1V), clamp one conductor |
| `noise above 7.5 mV` | current flowing during `cal zero` | remove the CT from the wire |
| `flash write/read-back failed` | NVS problem | repeat; previous calibration is still active |
| `not enough valid windows` | settling, disturbed windows | wait 1 s after boot, check `diag` |

---

## 6. Calibration record sheet

| Field | R | Y | B |
|---|---|---|---|
| Date / operator | | | |
| Reference meter (make, model, accuracy) | | | |
| Load used | | | |
| Bias at step 1 (mV) | | | |
| Noise floor stored (mV) | | | |
| Reference current (A) | | | |
| Measured CT rms (mV) | | | |
| Gain stored (A/mV) | | | |
| Deviation from 0.030 (%) | | | |
| Verification: meter (A) / board (A) / error | | | |
| `cal show` after power cycle identical (yes/no) | | | |
