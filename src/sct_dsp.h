/**
 * @file sct_dsp.h
 * @brief Pure signal processing on one channel of a raw window (no RTOS, no hardware): mean, whole-cycle detection,
 *        AC RMS and diagnostic statistics. Input samples are 12-bit codes, converted with the raw->mV table.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace dsp {

/** Whole mains cycles found by rising mean crossings. */
struct Cycles {
    bool     valid;     /**< at least two whole cycles with a plausible frequency */
    uint32_t cycles;    /**< number of whole cycles between first and last */
    float    freq_hz;   /**< from the interpolated crossing times */
    size_t   first;     /**< first sample index of the whole-cycle span */
    size_t   last;      /**< one past the last sample index */
};

/** Statistics over a sample span. */
struct Stats {
    size_t   samples;
    uint16_t raw_min;
    uint16_t raw_max;
    float    mean_mv;     /**< DC level at the pin (= bias) */
    float    rms_ac_mv;   /**< RMS of (sample - mean): the DC level never enters the RMS */
    float    peak_hi_mv;
    float    peak_lo_mv;
    bool     clipped;     /**< a sample at an ADC end code or above clip_mv */
    bool     near_limit;  /**< a sample above warn_mv */
    bool     flat;        /**< every sample identical: sensor missing or input stuck */
};

/**
 * @brief Mean of n samples in mV.
 * @param raw first sample of the channel; consecutive samples are `stride` uint16_t apart.
 */
float mean_mv(const uint16_t *raw, size_t n, size_t stride, const uint16_t *lut);

/**
 * @brief Locate rising crossings of the mean (with hysteresis, linear interpolation between samples) and return the
 *        span that holds a whole number of cycles. Invalid if fewer than min_crossings were found or the frequency is
 *        outside [fmin, fmax].
 */
Cycles find_cycles(const uint16_t *raw, size_t n, size_t stride, const uint16_t *lut, float mean_ref_mv, float hyst_mv,
                   float fs_hz, uint32_t min_crossings, float fmin_hz, float fmax_hz);

/**
 * @brief Statistics over samples [first, last).
 * @param raw_fullscale highest ADC code (4095): a sample at 0 or at this code counts as clipped.
 */
Stats stats(const uint16_t *raw, size_t first, size_t last, size_t stride, const uint16_t *lut, float clip_mv,
            float warn_mv, uint16_t raw_fullscale);

/**
 * @brief Remove the electronic noise floor in quadrature: sqrt(max(rms^2 - noise^2, 0)).
 *        Independent noise adds in power, not amplitude, so it is subtracted the same way.
 */
float remove_noise(float rms_mv, float noise_mv);

}  // namespace dsp
