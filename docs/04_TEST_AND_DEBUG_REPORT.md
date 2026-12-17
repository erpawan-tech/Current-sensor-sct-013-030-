# 04 - Test and debug report: SCT-013-030 current channels

| | |
|---|---|
| Device under test | ESP32-S3-WROOM-1 (N16R8) board, three SCT-013-030 channels (IO12 / IO13 / IO14), 0.96" SSD1315 OLED |
| Measurement chain | as described in [02_SOFTWARE_DESIGN.md](02_SOFTWARE_DESIGN.md): 2 kHz sampling, whole-cycle RMS, eFuse ADC table, noise floor + gain |
| Test period | December 2026 |
| Tested by | erpawan-tech |

> **Scope of evidence.** The bench measurements below were taken on the board with the original firmware, which uses the same sampler, DSP and calibration rules as the program in this repository. The program in `src/` is a standalone extraction of that chain; it builds without errors or warnings (ESP-IDF 5.3, `espressif32@6.9.0`) but **has not yet been re-run on the board as a standalone image**. Nothing in this report is a certified accuracy figure.

---

## 1. Summary

| Item | Result |
|---|---|
| Circuit checked against the schematic | **pass** - bias 12 k/12 k + 10 uF, 1 k series, 3 V zener, TVS, sleeve = bias, tip = signal |
| Bias DC level with CTs connected | **1.503-1.511 V** at no load, **1.493-1.498 V at 3.5 A** (nominal 1.650 V); validity band set to 1400-1800 mV; open item |
| Noise floor, CT not on a wire | **0.8 - 3.2 mV rms** (0.03 - 0.1 A equivalent) |
| Noise floors stored | R 2.62 mV, Y 1.26 mV, B 0.83 mV |
| Load test 0.6 A (R, Y, B, uncalibrated) | board 0.60-0.63 A vs clamp meter 0.6 A on all three channels (section 6) |
| Turn test (R, 2 turns vs 1 turn) | signal ratio 1.96 (expected 2.00) |
| Crosstalk | none seen: unloaded channels stayed at their noise level |
| Sampler | 2000 Hz, period 480-520 us, 0 missed ticks, 0 dropped windows over the whole test |
| Load test 3.5 A (R, Y, B, uncalibrated) | board 3.50 / 3.54 / 3.53 A vs clamp meter 3.5 A; the three channels agree within 1.1 % (section 6.4) |
| Clamp not fully closed | reads about 17 % low (B: 2.92 A instead of 3.53 A) - found and corrected during the test |
| Gain calibration (`cal gain`) | not yet stored |
| OLED | used on the bench to read the currents |
| Accuracy over the range | **not demonstrated** (see section 8) |

---

## 2. Test set-up

```
 resistive test load  <--- single conductor --->  mains (isolated, qualified person)
                               |
                 SCT-013-030 clamp + reference clamp meter on the same wire
                               |
                         3.5 mm jack -> board -> ESP32-S3 (ADC2)
                                                   |-- OLED (I2C)
                                                   '-- USB-UART -> PC serial terminal
```

Instruments: reference clamp meter (model and accuracy not recorded; one decimal at the 0.6 A range), digital multimeter for DC levels, serial terminal at 115200 baud (log captured on a PC).

---

## 3. Test 1 - Circuit verification

**Goal:** confirm the front-end on the board matches the design before applying any signal.

**Method:** compared the schematic nets and the fitted parts for all three channels.

**Result (pass):**
- Sleeve -> bias node (3.3 V -> 12 k -> node -> 12 k -> GND, 10 uF to GND).
- Tip -> 1 k -> ADC pin; 3 V zener from the ADC pin to GND; SMAJ5.0CA TVS between tip and sleeve; ring not connected.
- No capacitor at the ADC node, no burden resistor on the board (correct for the voltage-output SCT-013-030).
- ADC pins IO12 / IO13 / IO14 = ADC2 CH1 / CH2 / CH3.

---

## 4. Test 2 - DC bias level (debug finding)

**Goal:** check that the AC signal is centred in the ADC window.

**Expected:** 3.3 V x 12 k / 24 k = **1.650 V** (calc; 1.567-1.732 V with 5 % resistors).

**Observed:** with the SCTs connected, the bias at the ADC pins read **about 1.505 V**.

**Analysis:**
- 1.505 V is 145 mV low. With the 6 k Thevenin resistance of the divider this corresponds to about 24 uA drawn from the node (calc).
- The DC path from the bias node to GND through the CT is: sleeve -> CT burden resistor -> tip -> 1 k -> 3 V zener -> GND. A 3 V zener biased at about 1.5 V can leak in the tens of microamps, which matches the size of the drop. **Suspected cause: zener leakage. Not verified** (would need the zener datasheet curve or removing one zener).
- **Effect on the measurement:** none on the RMS, because the firmware measures the real DC level in every window and subtracts it.

**Follow-up on 2026-12-17 - the bias drops further with load current:**

| Channel | Bias, no load | Bias at 3.5 A | Drop |
|---|---|---|---|
| R | 1507-1508 mV | 1493.0-1493.7 mV | 14-15 mV |
| Y | 1510.7-1511.0 mV | 1498.0-1498.6 mV | 12-13 mV |
| B | 1509.1-1509.4 mV | 1494.9-1495.5 mV | 14 mV |

The drop appeared as soon as the load was on and disappeared as soon as it was removed (R: 1493.7 -> 1508.0 mV within one 10 s log interval). A zener leakage that grows on the positive signal peaks would explain it (more average current drawn from the bias node), but this is **not verified**. At 3.5 A the bias fell **below 1500 mV**, so the first limit (1500 mV) flagged every loaded channel as `BIAS` and would have **blocked the gain calibration**.

**Decision:** `BIAS_MIN_MV` changed from 1500 to **1400 mV** in [`src/app_config.h`](../src/app_config.h), based on these measurements. The check still catches what it is for: an unplugged CT (pin near 0 V) or a broken bias divider. The drop at higher currents (10-24 A) has not been measured and must be checked before relying on the limit there. Hardware fix for the next board revision: [06_HARDWARE_IMPROVEMENTS.md, HW-1](06_HARDWARE_IMPROVEMENTS.md#hw-1---bias-too-low-and-pulled-down-by-the-load-current-priority-high).

---

## 5. Test 3 - Noise floor and pickup

### 5.1 CT not around any wire
**Method:** CT plugged in, clamp closed, no conductor. `status` over several windows, then `cal zero` per channel.

**Result:** RMS at the pin 0.8 - 3.2 mV across the channels (0.03 - 0.1 A equivalent with the datasheet gain). Stored floors: **R 2.62 mV, Y 1.26 mV, B 0.83 mV**. All below the 7.5 mV acceptance limit.

### 5.2 CT clamped on wires (debug finding)
**Observation:** with the CTs clamped on the wires, every channel showed about **20 mV rms** (about 0.6 A with the datasheet gain). The signal disappeared when the CTs were taken off the wires, so it came through the CTs, not from the board electronics.

**Analysis:** 20 mV rms = 0.6 A x 33.3 mV/A, which is consistent with a real load current of about 0.6 A on the wire. The alternative was magnetic pickup from nearby conductors.

**Follow-up in test 4 (section 6):** with a 0.6 A load confirmed by the clamp meter, each channel reads 20.5-21.0 mV rms, and only the channel whose CT is on the loaded wire shows it (the others stay at 0.6-3.5 mV). This matches the earlier ~20 mV observation and points to a real load current of about 0.6 A, not pickup.

---

## 6. Test 4 - Load tests

**Goal:** compare the board reading with a reference clamp meter at a low and a medium current.

### 6.1 Set-up and method (2026-12-17)
- One load of about 0.6 A on a single conductor, moved from channel to channel: **R, then Y, then B**. Only one channel carried current at a time.
- The reference clamp meter on the same conductor read **0.6 A** for every step (meter shows one decimal at this range).
- R was first measured with the wire passed **twice** through the CT (2 turns), then once (1 turn). Y and B: 1 turn.
- Board values were logged over the serial console every 10 s (each line = one 220 ms window). Log extract: [`test_logs/2026-12-17_load_0p6A.log`](test_logs/2026-12-17_load_0p6A.log).
- **No gain calibration** was applied to the current channels: the board converts with the datasheet ratio **0.030 A/mV** (30 A : 1 V).

### 6.2 Results

| Phase | Turns | Windows | CT signal, mean (range) mV rms | Board, sensor current (A) | Board, wire current (A) | Clamp meter (A) | Difference |
|---|---|---|---|---|---|---|---|
| Baseline (no load) | - | 2 | R 3.1-3.5, Y 0.9-1.0, B 0.6-0.7 | 0.00-0.07 | - | 0 | - |
| R | 2 | 7 | 40.27 (40.2-40.4) | 1.208 | **0.604** (÷ 2) | 0.6 | +0.004 A |
| R | 1 | 9 | 20.53 (20.3-20.7) | 0.616 | **0.616** | 0.6 | +0.016 A (+2.7 %) |
| Y | 1 | 5 | 20.98 (20.9-21.0) | 0.629 | **0.629** | 0.6 | +0.029 A (+4.9 %) |
| B | 1 | 7 | 20.73 (20.6-20.9) | 0.622 | **0.622** | 0.6 | +0.022 A (+3.7 %) |

Other observations during the test:
- **Waveform:** peaks R(1 turn) 1472/1535 mV, Y 1479/1540 mV, B 1477/1537 mV around the bias; half peak-to-peak / rms = 30-31.5 mV / 20.5-21 mV = 1.45-1.54, consistent with a sine (1.414) plus a few mV of noise on the single-sample peaks.
- **Frequency** found from the current itself: 49.98-50.12 Hz, 9-10 whole cycles per window.
- **Bias** during the test: R 1503-1505 mV, Y 1509-1510 mV, B 1507 mV (see test 2).
- **Crosstalk:** the two unloaded channels stayed at their noise level (0.6-3.5 mV) while the third carried 0.6 A.
- **Stability:** the spread inside each step was 0.1-0.4 mV (0.5-2 %).
- **Sampler:** 2000 Hz, period 480.0-519.7 us, 0 missed ticks, 0 dropped windows during the whole test.

### 6.3 Interpretation
- **Turns:** N turns through the CT multiply the signal by N. The R test gave 40.27 / 20.53 = **1.96** (expected 2.00, -2 %); the difference is within the meter resolution and load variation between the two steps. Passing the wire N times is a valid way to raise a small test current; the reference current is then N x the meter reading.
- **Agreement:** all three channels read **0.60-0.63 A** against a meter reading of 0.6 A, **without any gain calibration**. This confirms the wiring, the bias, the sampling, the RMS and the datasheet ratio on all three channels.
- **Limits of this result:** at 0.6 A the signal is only about 27 ADC steps rms; the meter shows one decimal (0.6 A can be 0.55-0.65 A); the noise floor (0.6-3.5 mV) is not removed by the indicative calculation. The 2.7-4.9 % differences are therefore **within the uncertainty of this test** and must not be used as gain corrections. 0.6 A is also below the 2.5 A minimum for `cal gain` (by design).

### 6.4 Load test 3.5 A (2026-12-17)

**Method:** the same steps as 6.1 with a larger resistive load: 1 turn, the load moved **R -> Y -> B**, one channel at a time. The clamp meter read **3.5 A** (read on Y; the same load was moved to R and B without changing it, so R and B were not read separately). The load itself varies slightly. No gain calibration applied (datasheet 0.030 A/mV). Log extract: [`test_logs/2026-12-17_load_3p5A.log`](test_logs/2026-12-17_load_3p5A.log).

| Phase | Turns | Windows | CT signal, mean (range) mV rms | Board (A) | Clamp meter (A) | Difference | Implied gain (A/mV) |
|---|---|---|---|---|---|---|---|
| R | 1 | 14 | 116.66 (115.8-118.3) | **3.50** | 3.5 (same load) | 0.0 % | 0.03000 |
| Y | 1 | 6 | 117.95 (117.3-118.9) | **3.54** | 3.5 | +1.1 % | 0.02967 |
| B | 1 | 9 | 117.63 (116.7-119.2) | **3.53** | 3.5 (same load) | +0.8 % | 0.02975 |

*Implied gain = 3.5 A / mean signal. Shown for information only: it is not stored, because the meter has one decimal (3.45-3.55 A = +/-1.4 %), and R/B were not read at the same moment.*

Other observations:
- **Waveform:** R peaks 1320-1321 / 1651-1656 mV around 1493 mV: half peak-to-peak / rms = 167 / 116.7 = 1.43, a clean sine.
- **Frequency** from the current: 49.94-49.97 Hz, 9-10 whole cycles per window.
- **Spread** inside one phase: 115.8-118.3 mV on R over 14 windows (2.1 %), mostly the load itself.
- **Crosstalk:** unloaded channels stayed at 0.7-2.7 mV while another carried 3.5 A.
- **Bias drop under load:** see section 4.
- **Sampler:** 2000 Hz, period 486.6-513.5 us, 0 missed ticks, 0 dropped windows.

**Debug finding - clamp not fully closed (B, 12:27-12:31):** B first read **95.5-97.9 mV = 2.86-2.94 A**, about 17-19 % lower than R and Y for the same load. After the clamp was opened and closed properly, B read 116.7-119.2 mV = 3.53 A. A gap in the split core lowers the output strongly. Every installation and calibration must check that the clamp is latched; a channel that reads much lower than the others for the same current points to this first.

**Interpretation:**
- Without any calibration, all three channels read the 3.5 A load within **0.0 to +1.1 %** of the meter and within **1.1 %** of each other. The CT tolerance is +/-1 % (datasheet), so the datasheet ratio already gives a good first result on this hardware.
- Between the 0.6 A and the 3.5 A tests the implied gain moves from 0.029 to 0.030 A/mV; with a one-decimal meter at 0.6 A (+/-8 %) this is within the uncertainty, so **no non-linearity can be claimed from these data**.

### 6.5 Still to do
- Store each channel's gain with `cal gain r|y|b <amps>` (needs a stable load of 2.5-24 A and the meter read at the same moment).
- Verify at a second current (e.g. 8-10 A) with a meter that shows two decimals.

---

## 7. Problems found and how they were handled

| # | Observation | Cause | Action / status |
|---|---|---|---|
| 1 | Bias 1.503-1.511 V instead of 1.650 V with the CTs connected, and 13-15 mV lower again at 3.5 A | zener leakage suspected (not verified) | RMS unaffected (DC removed per window); `BIAS_MIN_MV` lowered from 1500 to 1400 mV so the gain calibration is not blocked; open for a board revision |
| 2 | ~20 mV rms on every channel with the CTs on the wires | real load current (~0.6 A) or pickup | load test with the clamp meter (section 6): 0.6 A load gives 20.5-21 mV on the loaded channel only, so it was real current |
| 5 | Wire passed twice through the R clamp read double (1.21 A for a 0.6 A load) | 2 turns = 2 x the ampere-turns, as expected for a CT | divide by the number of turns; documented as a method to raise small test currents |
| 6 | B read 2.86-2.94 A while R and Y read 3.5 A for the same load | split core not fully closed | clamp re-closed: B read 3.53 A; check added to the calibration manual |
| 7 | Load showed on R when it was meant to be on Y | the channel is set by the **jack** the plug is in, not by the sensor | plug/clamp corrected; label the CT cables R/Y/B |
| 3 | A small current shows a few hundredths of an amp even with no load | electronic noise floor 0.8-3.2 mV | noise floor measured per channel and removed in quadrature; display shows 0.00 below 0.05 A |
| 4 | Gain calibration refused for currents below 2.5 A | by design: < 110 ADC steps rms | use a load of 2.5-24 A for `cal gain` |

---

## 8. Accuracy statement
- **What is shown:** the hardware chain works on all three channels; the bias is inside its band; the noise floor is low (0.03-0.1 A equivalent); using only the datasheet ratio, every channel agrees with the clamp meter at 0.6 A (0.60-0.63 A) and at 3.5 A (3.50-3.54 A, 0 to +1.1 %); the three channels agree with each other within 1.1 % at 3.5 A; no crosstalk between channels; 2 turns give 1.96 x the signal.
- **What is not shown:** a stored per-channel gain (`cal gain`), accuracy better than the meter's one-decimal resolution, linearity at 10-24 A, temperature drift, long-term drift, a second independent reference instrument, three-phase operation with all channels loaded at once.
- **Expected limits (calc, not measured):** CT +/-1 %; ESP32-S3 ADC total error +/-50 mV over 0-2900 mV (a gain error that calibration removes); resolution 0.023 A per ADC step before averaging.

---

## 9. Open items
1. Store each channel's gain with `cal gain` at a stable 2.5-24 A load, meter read at the same moment (section 6.5).
2. Verify at a second current (e.g. 8-10 A) after the gain calibration, with a meter that shows two decimals.
3. Confirm the cause of the low and load-dependent bias (zener leakage) and measure the drop at 10-24 A.
4. Re-run all tests with the standalone program in this repository and update this report.
