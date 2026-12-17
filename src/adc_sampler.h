/**
 * @file adc_sampler.h
 * @brief 2 kHz, three-channel ADC sampler for the SCT inputs (IO12/IO13/IO14 = ADC2 CH1..CH3).
 *
 * A hardware timer (gptimer, 1 MHz resolution) fires every SAMPLE_PERIOD_US. Its ISR only wakes the sampler task
 * (core 1, high priority), which reads R, Y, B with the oneshot driver and stores the 12-bit codes in one of two
 * window buffers. A full buffer (WINDOW_ROWS rows = 11 mains cycles) is handed to the measurement task through a
 * queue while the sampler continues in the other buffer, so the sampler never waits for the processing code.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "app_config.h"
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

/** One captured window of raw codes, row = one timer tick, column = channel R, Y, B. */
struct RawWindow {
    uint16_t raw[WINDOW_ROWS][SCT_CHANNELS];
    uint32_t seq;         /**< window counter since boot */
    uint32_t t_end_ms;    /**< uptime when the last row was stored */
    bool     disturbed;   /**< a tick was missed or a conversion failed inside this window */
};

/** Timing statistics of the sampler (cumulative since boot, min/max reset with sampler_reset_timing()). */
struct SamplerTiming {
    uint32_t ticks;            /**< ticks handled */
    uint32_t missed_ticks;     /**< timer alarms that arrived while the previous tick was still running */
    uint32_t read_errors;      /**< failed oneshot conversions */
    uint32_t dropped_windows;  /**< windows discarded because the consumer still held the other buffer */
    uint32_t period_min_us;    /**< shortest measured distance between two ticks */
    uint32_t period_max_us;    /**< longest measured distance between two ticks */
    uint32_t conv3_avg_us;     /**< average time for the three conversions of one tick */
    uint32_t conv3_max_us;     /**< longest time for the three conversions of one tick */
};

/**
 * @brief Configure ADC2 CH1..CH3 (12 dB, 12 bit), build the raw->mV table from the eFuse calibration and start the
 *        sampler task and the timer.
 * @param ready_q queue of uint8_t buffer indices (length >= 1) that receives every completed window.
 * @return ESP_OK, ESP_ERR_INVALID_ARG (null queue), ESP_ERR_INVALID_STATE (already started) or the ESP-IDF error of the
 *         failing ADC / timer / task call. On error nothing keeps running.
 */
esp_err_t sampler_start(QueueHandle_t ready_q);

/** @brief Window buffer by index as posted to the queue; nullptr for an invalid index. */
const RawWindow *sampler_window(uint8_t index);

/** @brief Give a window buffer back to the sampler after processing it. Must be called for every received index. */
void sampler_release(uint8_t index);

/** @brief Raw code (0..4095) to millivolt-at-pin table (4096 entries); nullptr before sampler_start(). */
const uint16_t *sampler_lut(void);

/** @brief true if the factory eFuse ADC calibration was available (false = nominal linear table, lower accuracy). */
bool sampler_efuse_calibrated(void);

/** @brief Copy of the timing statistics. */
void sampler_get_timing(SamplerTiming *out);

/** @brief Restart the min/max/average timing figures (counters are kept). */
void sampler_reset_timing(void);
