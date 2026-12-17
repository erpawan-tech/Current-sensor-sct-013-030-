/**
 * @file measurement.h
 * @brief Measurement task: turns each raw window into calibrated RMS currents with validity flags, keeps a
 *        thread-safe snapshot for the OLED and the console, and runs calibration captures.
 */
#pragma once

#include <stdint.h>

#include "adc_sampler.h"
#include "app_config.h"
#include "calibration.h"
#include "esp_err.h"

/** Channel flags. A value is `valid` only if calibrated and none of CLIPPED, FLAT, BIAS_BAD is set. */
enum MeasFlag : uint16_t {
    MF_CLIPPED    = 1u << 0,   /**< a sample reached the ADC limit: RMS not trustworthy */
    MF_NEAR_LIMIT = 1u << 1,   /**< a sample above 2900 mV: little headroom */
    MF_FLAT       = 1u << 2,   /**< all samples identical: CT or bias missing */
    MF_BIAS_BAD   = 1u << 3,   /**< DC level outside 1400-1800 mV */
    MF_NO_FREQ    = 1u << 4,   /**< no whole cycle found: full window used (normal for no or very small current) */
    MF_SETTLING   = 1u << 5,   /**< first 500 ms after boot */
    MF_DISTURBED  = 1u << 6,   /**< missed tick or conversion error in this window */
    MF_NOT_CAL    = 1u << 7,   /**< gain not calibrated: amps from the datasheet ratio (indicative) */
};

/** Result of one channel for the latest window. */
struct ChannelResult {
    float    amps;        /**< RMS current of the latest window (noise removed; datasheet gain if not calibrated) */
    float    amps_disp;   /**< same, EMA-smoothed for the display only */
    float    rms_mv;      /**< AC RMS at the CT output in mV, before noise removal */
    float    bias_mv;     /**< DC level at the pin */
    float    peak_hi_mv;
    float    peak_lo_mv;
    uint16_t raw_min;
    uint16_t raw_max;
    float    freq_hz;     /**< 0 when MF_NO_FREQ */
    uint32_t samples;     /**< samples used for the RMS */
    uint16_t flags;       /**< MeasFlag bits */
    bool     valid;
};

/** Latest results of all channels. */
struct MeasSnapshot {
    ChannelResult ch[SCT_CHANNELS];
    uint32_t      window_seq;
    uint32_t      t_ms;      /**< uptime of the window */
    uint32_t      windows;   /**< windows processed since boot */
};

/** Calibration capture state. */
enum CaptureState : uint8_t { CAP_IDLE = 0, CAP_RUNNING, CAP_DONE };

/** @brief Start the ADC sampler and the measurement task. Call after cal_init(). */
esp_err_t meas_start(void);

/** @brief Copy of the latest snapshot (thread safe). */
void meas_get(MeasSnapshot *out);

/**
 * @brief Begin a capture of CAL_CAPTURE_WINDOWS usable windows on one channel (0 = R, 1 = Y, 2 = B).
 *        Settling or disturbed windows are skipped. Starting a new capture abandons a previous one.
 */
bool meas_capture_start(int ch);

/** @brief State of the capture; when CAP_DONE, *out receives the aggregate (and the state returns to CAP_IDLE). */
CaptureState meas_capture_take(CalCapture *out);

/** @brief Abandon a running capture. */
void meas_capture_cancel(void);

/** @brief Short text for the most important flag of a channel ("OK", "CLIP", "BIAS", ...). */
const char *meas_flag_text(uint16_t flags);
