/**
 * @file app_config.h
 * @brief Every pin, address, rate, threshold and calibration limit of the SCT-013-030 current monitor.
 *
 * No numeric constant that describes hardware or a limit is allowed anywhere else in the code.
 * Evidence tags: [DS-SCT] YHDC SCT013-030 datasheet (docs/datasheet), [DS-S3] ESP32-S3 datasheet,
 * [DS-OLED] DM-OLED096-636 module datasheet, [SCH] board schematic, [CALC] arithmetic from those.
 */
#pragma once

#include <stdint.h>

#define APP_VERSION                 "1.0.0"      /* keep identical to PROJECT_VER in CMakeLists.txt */

/* -------------------------------------------------------------------------------------------------------------------
 * Pins (ESP32-S3-WROOM-1). Changing a pin here is the only edit needed for another board.
 * ----------------------------------------------------------------------------------------------------------------- */
#define PIN_SCT_R                   12           /* [SCH] SCT_R -> IO12 = ADC2_CH1 [DS-S3] */
#define PIN_SCT_Y                   13           /* [SCH] SCT_Y -> IO13 = ADC2_CH2 [DS-S3] */
#define PIN_SCT_B                   14           /* [SCH] SCT_B -> IO14 = ADC2_CH3 [DS-S3] */
#define PIN_I2C_SDA                 1            /* [SCH] I2C_SDA -> IO1 (4.7 k pull-up to 3.3 V on the board) */
#define PIN_I2C_SCL                 2            /* [SCH] I2C_SCL -> IO2 (4.7 k pull-up to 3.3 V on the board) */

/* -------------------------------------------------------------------------------------------------------------------
 * Sensor and analog front-end
 * ----------------------------------------------------------------------------------------------------------------- */
#define SCT_CHANNELS                3u           /* R, Y, B */
#define CT_RATED_A_RMS              30.0f        /* [DS-SCT] 30 A rms in ... */
#define CT_RATED_OUT_MV_RMS         1000.0f      /* [DS-SCT] ... 1 V rms out (built-in burden resistor) */
#define CT_NOMINAL_A_PER_MV         (CT_RATED_A_RMS / CT_RATED_OUT_MV_RMS)   /* 0.030 A/mV, indicative only */
#define FE_RATIO_CURRENT            1.0f         /* [SCH] jack tip -> 1 k -> ADC pin: no divider */
#define BIAS_NOMINAL_MV             1650u        /* [SCH] 3.3 V -> 12 k / 12 k, 10 uF -> jack sleeve */
#define BIAS_MIN_MV                 1400u        /* measured 2026-12-17: 1503-1511 mV at no load, 1493-1498 mV at 3.5 A (drop grows with
                                                  * current, zener leakage suspected). 1400 keeps margin; an unplugged CT reads near 0 V */
#define BIAS_MAX_MV                 1800u
#define BIAS_SETTLE_MS              500u         /* [CALC] Thevenin 6 k x 10 uF: tau 60 ms, 5 tau = 300 ms, rounded up */

/* -------------------------------------------------------------------------------------------------------------------
 * ADC and sampling
 * ----------------------------------------------------------------------------------------------------------------- */
#define SAMPLE_RATE_HZ              2000u        /* per channel; 40 samples per 50 Hz cycle */
#define SAMPLE_PERIOD_US            (1000000u / SAMPLE_RATE_HZ)
#define MAINS_HZ_NOMINAL            50u
#define WINDOW_CYCLES               10u          /* whole cycles used for one RMS value (200 ms at 50 Hz) */
#define WINDOW_ROWS                 (((WINDOW_CYCLES + 1u) * SAMPLE_RATE_HZ) / MAINS_HZ_NOMINAL)  /* 440: 11 cycles captured */
#define ADC_RAW_FULLSCALE           4095u        /* 12-bit */
#define ADC_FULLSCALE_MV            3100u        /* about 0-3.1 V at 12 dB attenuation (nominal fallback table only) */
#define ADC_CLIP_MV                 3050u        /* peak >= this -> CLIPPED */
#define ADC_WARN_MV                 2900u        /* peak >= this -> NEAR_LIMIT ([DS-S3] 12 dB range is 0-2900 mV) */
#define FREQ_HYST_MV                20u          /* zero-crossing hysteresis at the pin (small: 0.6 A = 28 mV peak) */
#define FREQ_MIN_HZ                 45.0f
#define FREQ_MAX_HZ                 65.0f
#define FREQ_MIN_CROSSINGS          3u           /* rising crossings needed (= 2 whole cycles) */

/* -------------------------------------------------------------------------------------------------------------------
 * Calibration limits (derived from the circuit, the CT and the ADC)
 * ----------------------------------------------------------------------------------------------------------------- */
#define CAL_CAPTURE_WINDOWS         10u          /* about 2.2 s of averaging */
#define CAL_CAPTURE_TIMEOUT_MS      8000u
#define CAL_REF_I_MIN               2.5f         /* A: 83 mV rms = about 110 ADC steps rms at the pin */
#define CAL_REF_I_MAX               24.0f        /* A: pin peak 2.78 V, below the 3 V zener knee and the ADC limit */
#define CAL_MIN_SIGNAL_MV           76.0f        /* rms at the pin: 100 ADC steps */
#define CAL_GAIN_TOL_PCT            10.0f        /* gain must be within +/-10 % of 0.030 A/mV (rejects SCT013-020/-050) */
#define CAL_STABILITY_PCT           2.0f         /* (max - min) / mean over the captured windows */
#define CAL_NOISE_MAX_MV            7.5f         /* zero capture refused above this: a real current is present */
#define CAL_NOISE_SPREAD_MAX_PCT    50.0f
#define CAL_FREQ_MIN_HZ             47.5f
#define CAL_FREQ_MAX_HZ             52.5f

/* -------------------------------------------------------------------------------------------------------------------
 * OLED (DM-OLED096-636, SSD1315 controller, 128 x 64, I2C)
 * ----------------------------------------------------------------------------------------------------------------- */
#define I2C_FREQ_HZ                 100000u
#define I2C_TIMEOUT_MS              50
#define OLED_I2C_ADDR               0x3Cu        /* [DS-OLED] 0x78 written as 8-bit = 0x3C 7-bit */
#define OLED_WIDTH                  128u
#define OLED_PAGES                  8u           /* 64 rows / 8 */
#define OLED_POWER_ON_DELAY_MS      100u         /* [DS-OLED sec. 8.1] clear RAM, wait, then display on */
#define OLED_REFRESH_MS             500u
#define OLED_RETRY_MS               5000u        /* re-initialise interval when the display is missing */
#define OLED_ZERO_BELOW_A           0.05f        /* display shows 0.00 below this (noise); log keeps the value */

/* -------------------------------------------------------------------------------------------------------------------
 * Tasks (core 1 = real-time sampling, core 0 = everything else)
 * ----------------------------------------------------------------------------------------------------------------- */
#define TASK_SAMPLER_PRIO           20
#define TASK_SAMPLER_STACK          4096u
#define TASK_SAMPLER_CORE           1
#define TASK_MEAS_PRIO              16
#define TASK_MEAS_STACK             4096u
#define TASK_MEAS_CORE              1
#define TASK_OLED_PRIO              5
#define TASK_OLED_STACK             4096u
#define TASK_CONSOLE_PRIO           4
#define TASK_CONSOLE_STACK          4096u
#define DISPLAY_FILTER_ALPHA        0.30f        /* EMA weight of the newest value on the OLED only */
#define LOG_PERIOD_MS               1000u        /* periodic serial line when 'log on' */

static_assert(WINDOW_ROWS == 440u, "window size changed: re-check the buffer budget");
static_assert(CAL_REF_I_MIN < CAL_REF_I_MAX, "calibration reference range");
