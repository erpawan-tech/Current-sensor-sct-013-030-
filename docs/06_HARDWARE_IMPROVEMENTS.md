# 06 - Hardware improvements for the next board revision

Findings from the bench tests ([04_TEST_AND_DEBUG_REPORT.md](04_TEST_AND_DEBUG_REPORT.md)) that should be fixed in hardware. Each item gives the evidence, the cause, the proposed change and how to verify it. The proposals are **not yet built or tested**.

---

## HW-1 - Bias too low and pulled down by the load current (priority: high)

### Evidence (2026-12-17)

| Channel | Nominal | Bias, CT plugged in, no load | Bias at 3.5 A | Drop under load |
|---|---|---|---|---|
| R | 1650 mV | 1507-1508 mV | 1493.0-1493.7 mV | 14-15 mV |
| Y | 1650 mV | 1510.7-1511.0 mV | 1498.0-1498.6 mV | 12-13 mV |
| B | 1650 mV | 1509.1-1509.4 mV | 1494.9-1495.5 mV | 14 mV |

- About 140 mV below nominal at no load, and lower again under load. The drop appears with the load and disappears as soon as it is removed.
- The drop at 10-24 A has **not** been measured (no load available).

### Why it matters
The RMS is not affected (the firmware removes the measured DC level in every window). But the firmware uses the bias as a **fault detector** (unplugged CT, broken divider). With a 1500 mV limit, a loaded channel was flagged as faulty: calibration was refused and, in a control application, a running load would be stopped as "measurement lost". The limit was lowered to **1400 mV** as a firmware workaround. That works at 3.5 A but has unknown margin at higher currents.

### Probable cause (not verified)
```
3.3 V --12k--+--12k-- GND          bias node, Thevenin resistance 6 k
             |
          sleeve --[CT burden]-- tip --1k--+-- ADC pin
                                           |
                                     3 V zener --> GND
```
The 3 V zener sits on a pin that idles at about 1.5 V, close to its knee. Its leakage current flows **from the bias node** through the CT burden and the 1 k resistor to GND. With the 6 k source resistance of the divider, about 24 uA of leakage gives the 140 mV seen at no load (calc). On the positive half-cycles the pin rises towards the knee and the leakage grows sharply, so the average leakage, and the drop, increase with the signal amplitude. This fits both observations.

### Proposed changes (choose one or combine)

| Option | Change | Effect | Notes |
|---|---|---|---|
| **A** (recommended) | Replace the 3 V zener by a **dual Schottky clamp to 3.3 V and GND** (e.g. BAT54S type, the same scheme as other ADC inputs on such boards) | almost no current at 0.2-3.1 V, so the bias stays at the divider value; the pin is still clamped to about -0.3 V / 3.6 V | check the reverse leakage in the diode datasheet at the operating temperature; the 1 k series resistor limits the clamp current |
| **B** | **Stiffer bias**: lower the divider resistance (e.g. 12 k/12 k -> 2.2 k/2.2 k, Thevenin 1.1 k) | the same leakage gives about 5.5 x less drop | costs 0.75 mA per channel from 3.3 V; keep the 10 uF (settling becomes faster) |
| **C** | **Buffered bias**: one rail-to-rail op-amp (voltage follower) driving the three sleeves from one divider, 10 uF at the output | near-zero source resistance; one bias for all channels | op-amp must be stable with the capacitive load (add a small series resistor); one part more |
| D | Reference instead of a divider | stable against 3.3 V rail changes | not needed for RMS (the DC level is measured), so lower value |

Option A removes the cause; B or C reduce the sensitivity to any remaining leakage. A + B is a cheap, robust pair.

### Verification after the change
1. No load: bias within 1650 +/- 85 mV (5 % resistors) on all three channels.
2. Load steps 0 -> 3.5 A -> 10 A (or turns: 3.5 A x 3 turns): bias change below 5 mV.
3. Then restore the firmware limit `BIAS_MIN_MV` to the tolerance-based value (1500-1550 mV) so that it detects faults sooner.

---

## HW-2 - No capacitor at the ADC pin (priority: medium)

The ADC node has 1 k series resistance and no capacitor to GND. The ESP32-S3 sample-and-hold capacitor is charged through the 1 k plus the CT burden at every conversion. On the bench the readings were stable (spread 0.1-0.4 mV), so this is not an observed problem, but a small capacitor is standard practice:
- **Proposal:** 10 nF C0G from the ADC pin to GND (1 k x 10 nF: corner about 16 kHz, no effect at 50 Hz-1 kHz; phase shift at 50 Hz about 0.2 deg).
- **Benefit:** a charge reservoir for the sampling capacitor and a little anti-aliasing for noise above the 1 kHz Nyquist limit.
- **Verify:** compare the RMS and noise floor before/after at 0 A and 3.5 A.

---

## HW-3 - Range limited to about 24 A (priority: depends on the application)

At 30 A the pin swings 0.24-3.06 V, which reaches the ADC limit and the clamp. The firmware treats 24 A as the top of the undistorted range.
- For loads above about 20 A continuous (with start-up peaks): use the **SCT-013-050** (50 A : 1 V) or a divider before the ADC; the firmware's gain-plausibility window (+/-10 % of 0.030 A/mV) must then be changed to the new ratio.
- For small loads (< 2 A) where resolution matters, several turns through the clamp raise the signal (2 turns measured: 1.96 x).

---

## HW-4 - Installation and wiring robustness (priority: medium)

| Finding on the bench | Improvement |
|---|---|
| A clamp that was not fully latched read **17 % low** (B: 2.9 A instead of 3.5 A) | use clamps with a positive latch, add a cable tie or clip; add "clamp latched" to the installation checklist |
| The load showed on the wrong channel because of the plug position | label jacks and CT cables R / Y / B, or use keyed / coloured connectors |
| An unplugged CT is detected only through the bias check | use a **switched 3.5 mm jack** whose switch contact tells the MCU (or pulls the pin to a known level) when no plug is present |
| CT cable runs 1 m next to mains wiring | route the CT leads away from power cables; keep the jack sleeve (bias) and tip as a twisted pair |

---

## Summary

| ID | Item | Priority | Type |
|---|---|---|---|
| HW-1 | Bias low and load-dependent: Schottky clamp and/or stiffer or buffered bias | high | circuit |
| HW-2 | 10 nF at the ADC pin | medium | circuit |
| HW-3 | Range above 24 A: SCT-013-050 or divider | application | sensor |
| HW-4 | Latching clamps, labelled/switched jacks, cable routing | medium | mechanical / wiring |
