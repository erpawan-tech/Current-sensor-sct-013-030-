/**
 * @file calibration.h
 * @brief Per-channel SCT calibration: data model, validation rules, gain/noise computation and persistent storage.
 *
 * Measurement chain (three separate stages, never merged):
 *   1. ADC code -> mV at the pin            : ESP32-S3 eFuse calibration table (adc_sampler)
 *   2. mV at the pin -> mV at the CT output : divide by FE_RATIO_CURRENT (1.0, no divider on the board)
 *   3. CT mV -> amps                        : amps = gain x sqrt(rms^2 - noise^2)   (this module)
 *
 * Storage: one record in NVS (namespace "sctcal"), magic + version + CRC-16/CCITT-FALSE. A record that fails any
 * check is ignored and every channel stays NOT_CALIBRATED.
 */
#pragma once

#include <stdint.h>

#include "app_config.h"
#include "esp_err.h"

/** State of one channel's calibration. */
enum CalStatus : uint8_t {
    CAL_NONE = 0,         /**< nothing stored: indicative value from the datasheet ratio only */
    CAL_ZERO_ONLY = 1,    /**< noise floor stored, gain not yet calibrated */
    CAL_DONE = 2,         /**< noise floor (optional) and gain stored against a reference meter */
};

/** Calibration data of one channel. */
struct CalChannel {
    uint8_t status;         /**< CalStatus */
    float   gain_a_per_mv;  /**< amps per mV rms at the CT output; 0 until calibrated */
    float   noise_mv;       /**< noise floor (mV rms at the pin) measured with no current */
    float   ref_a;          /**< reference current used for the gain (clamp meter reading) */
    float   meas_mv;        /**< measured CT rms at that moment */
};

/** Reasons a calibration capture is refused. */
enum CalReject : uint8_t {
    CAL_OK = 0,
    CAL_REJ_NO_DATA,      /**< not enough valid windows captured */
    CAL_REJ_REF_RANGE,    /**< reference outside CAL_REF_I_MIN..CAL_REF_I_MAX */
    CAL_REJ_SIGNAL_LOW,   /**< signal below CAL_MIN_SIGNAL_MV */
    CAL_REJ_CLIPPED,      /**< a window was clipped */
    CAL_REJ_BIAS,         /**< DC level outside BIAS_MIN_MV..BIAS_MAX_MV */
    CAL_REJ_FREQ,         /**< frequency outside CAL_FREQ_MIN_HZ..CAL_FREQ_MAX_HZ */
    CAL_REJ_UNSTABLE,     /**< the windows disagree by more than the allowed spread */
    CAL_REJ_GAIN_RANGE,   /**< gain not within +/-CAL_GAIN_TOL_PCT of the datasheet value: wrong CT or wiring */
    CAL_REJ_NOISE_HIGH,   /**< zero capture with a real current present */
    CAL_REJ_STORE,        /**< NVS write or read-back failed; previous calibration kept */
};

/** Aggregated result of a capture of CAL_CAPTURE_WINDOWS windows on one channel. */
struct CalCapture {
    uint32_t count;       /**< windows accumulated */
    float    sum_mv;      /**< sum of the rms values (mV at the CT output) */
    float    min_mv;
    float    max_mv;
    bool     clipped;     /**< any window clipped */
    bool     bias_ok;     /**< every window inside the bias band */
    bool     freq_ok;     /**< every window had a frequency inside the calibration band */
};

/** @brief Load the stored record into RAM (call once at boot, after nvs_flash_init()). Missing/corrupt = all NONE. */
esp_err_t cal_init(void);

/** @brief Copy of one channel's calibration (thread safe). Returns a zeroed record for an invalid channel. */
CalChannel cal_get(int ch);

/** @brief Human-readable text for a reject code. */
const char *cal_reject_text(CalReject r);

/** @brief Compute a noise floor from a capture. Pure: changes nothing. */
CalReject cal_compute_noise(const CalCapture *c, float *noise_mv_out);

/** @brief Compute a gain from a capture and a reference current. Pure: changes nothing. */
CalReject cal_compute_gain(const CalCapture *c, float ref_a, float *gain_out);

/** @brief Store a new noise floor for a channel (keeps its gain). Previous data stays on failure. */
CalReject cal_apply_noise(int ch, float noise_mv);

/** @brief Store a new gain for a channel. Previous data stays on failure. */
CalReject cal_apply_gain(int ch, float gain, float ref_a, float meas_mv);

/** @brief Erase a channel's calibration (back to NONE) and store. */
CalReject cal_clear(int ch);

/** @brief CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, no reflection, xorout 0). */
uint16_t cal_crc16(const uint8_t *data, uint32_t len);
