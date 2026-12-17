#include "adc_sampler.h"

#include <string.h>

#include "driver/gptimer.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"

namespace {

const char *TAG = "sampler";

constexpr adc_atten_t    kAtten = ADC_ATTEN_DB_12;    /* [DS-S3] 12 dB: about 0-3.1 V input range */
constexpr adc_bitwidth_t kWidth = ADC_BITWIDTH_12;
constexpr size_t         kLutSize = 4096u;
constexpr uint32_t       kTimerHz = 1000000u;         /* 1 count = 1 us */
constexpr uint8_t        kBuffers = 2u;

const int kPins[SCT_CHANNELS] = {PIN_SCT_R, PIN_SCT_Y, PIN_SCT_B};

adc_oneshot_unit_handle_t s_unit = nullptr;
adc_channel_t             s_chan[SCT_CHANNELS];
uint16_t                  s_lut[kLutSize];             /* 8 KB, static */
bool                      s_efuse = false;
bool                      s_started = false;

RawWindow                 s_buf[kBuffers];             /* 2 x 2.6 KB, static */
volatile bool             s_in_use[kBuffers] = {false, false};
QueueHandle_t             s_ready_q = nullptr;
gptimer_handle_t          s_timer = nullptr;
TaskHandle_t              s_task = nullptr;

portMUX_TYPE              s_lock = portMUX_INITIALIZER_UNLOCKED;
SamplerTiming             s_timing = {};
uint64_t                  s_conv_sum_us = 0u;
uint32_t                  s_conv_n = 0u;

/** Timer alarm (IRAM): only wakes the sampler task. */
bool IRAM_ATTR on_alarm(gptimer_handle_t, const gptimer_alarm_event_data_t *, void *ctx)
{
    BaseType_t woken = pdFALSE;
    vTaskNotifyGiveFromISR(static_cast<TaskHandle_t>(ctx), &woken);
    return woken == pdTRUE;
}

/** Fallback when the chip has no eFuse ADC calibration: straight line 0..ADC_FULLSCALE_MV. */
uint16_t nominal_mv(uint32_t raw)
{
    return static_cast<uint16_t>((raw * ADC_FULLSCALE_MV + ADC_RAW_FULLSCALE / 2u) / ADC_RAW_FULLSCALE);
}

esp_err_t adc_setup()
{
    adc_unit_t unit_first = ADC_UNIT_2;
    for (size_t i = 0; i < SCT_CHANNELS; ++i) {
        adc_unit_t unit;
        adc_channel_t ch;
        esp_err_t e = adc_oneshot_io_to_channel(kPins[i], &unit, &ch);
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "IO%d is not an ADC pin", kPins[i]);
            return e;
        }
        if (i == 0u) {
            unit_first = unit;
        } else if (unit != unit_first) {
            ESP_LOGE(TAG, "all SCT pins must be on the same ADC unit");
            return ESP_ERR_INVALID_ARG;
        }
        s_chan[i] = ch;
    }

    adc_oneshot_unit_init_cfg_t ucfg = {};
    ucfg.unit_id = unit_first;
    ucfg.ulp_mode = ADC_ULP_MODE_DISABLE;
    esp_err_t e = adc_oneshot_new_unit(&ucfg, &s_unit);
    if (e != ESP_OK) {
        return e;
    }
    for (size_t i = 0; i < SCT_CHANNELS; ++i) {
        adc_oneshot_chan_cfg_t ccfg = {};
        ccfg.atten = kAtten;
        ccfg.bitwidth = kWidth;
        e = adc_oneshot_config_channel(s_unit, s_chan[i], &ccfg);
        if (e != ESP_OK) {
            return e;
        }
    }

    /* Stage 1 of the measurement chain: the chip's factory (eFuse) curve-fitting calibration, evaluated once into a
     * 4096-entry table so the 2 kHz path costs one table lookup per sample. ESP32-S3 uses one curve per unit. */
    adc_cali_handle_t cali = nullptr;
    adc_cali_curve_fitting_config_t cc = {};
    cc.unit_id = unit_first;
    cc.chan = s_chan[0];
    cc.atten = kAtten;
    cc.bitwidth = kWidth;
    if (adc_cali_create_scheme_curve_fitting(&cc, &cali) == ESP_OK) {
        s_efuse = true;
        for (uint32_t raw = 0; raw < kLutSize; ++raw) {
            int mv = 0;
            if (adc_cali_raw_to_voltage(cali, static_cast<int>(raw), &mv) != ESP_OK || mv < 0) {
                mv = 0;
            }
            s_lut[raw] = static_cast<uint16_t>(mv > 0xFFFF ? 0xFFFF : mv);
        }
        adc_cali_delete_scheme_curve_fitting(cali);
    } else {
        s_efuse = false;
        ESP_LOGW(TAG, "no eFuse ADC calibration: nominal linear table, reduced accuracy");
        for (uint32_t raw = 0; raw < kLutSize; ++raw) {
            s_lut[raw] = nominal_mv(raw);
        }
    }
    return ESP_OK;
}

esp_err_t timer_start()
{
    gptimer_config_t tcfg = {};
    tcfg.clk_src = GPTIMER_CLK_SRC_DEFAULT;
    tcfg.direction = GPTIMER_COUNT_UP;
    tcfg.resolution_hz = kTimerHz;
    esp_err_t e = gptimer_new_timer(&tcfg, &s_timer);
    if (e != ESP_OK) {
        s_timer = nullptr;
        return e;
    }
    gptimer_event_callbacks_t cbs = {};
    cbs.on_alarm = on_alarm;
    gptimer_alarm_config_t acfg = {};
    acfg.alarm_count = SAMPLE_PERIOD_US;
    acfg.reload_count = 0;
    acfg.flags.auto_reload_on_alarm = true;
    e = gptimer_register_event_callbacks(s_timer, &cbs, xTaskGetCurrentTaskHandle());
    if (e == ESP_OK) { e = gptimer_enable(s_timer); }
    if (e == ESP_OK) { e = gptimer_set_alarm_action(s_timer, &acfg); }
    if (e == ESP_OK) { e = gptimer_start(s_timer); }
    if (e != ESP_OK) {
        gptimer_del_timer(s_timer);
        s_timer = nullptr;
    }
    return e;
}

void sampler_task(void *)
{
    if (timer_start() != ESP_OK) {
        ESP_LOGE(TAG, "timer start failed: sampling stopped");
        vTaskDelete(nullptr);
        return;
    }
    uint8_t  cur = 0u;
    size_t   row = 0u;
    uint32_t seq = 0u;
    bool     disturbed = false;
    int64_t  last_tick_us = 0;
    s_in_use[cur] = true;

    for (;;) {
        /* Wait for the timer. More than one pending notification means a tick was missed. */
        const uint32_t n = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(100));
        if (n == 0u) {
            disturbed = true;                                   /* the timer stopped: should never happen */
            continue;
        }
        const int64_t t0 = esp_timer_get_time();
        bool err = false;
        for (size_t c = 0; c < SCT_CHANNELS; ++c) {
            int v = 0;
            if (adc_oneshot_read(s_unit, s_chan[c], &v) != ESP_OK) {
                err = true;
                v = 0;
            }
            s_buf[cur].raw[row][c] = static_cast<uint16_t>(v & 0x0FFF);
        }
        const int64_t t1 = esp_timer_get_time();

        portENTER_CRITICAL(&s_lock);
        s_timing.ticks++;
        if (n > 1u) {
            s_timing.missed_ticks += n - 1u;
        }
        if (err) {
            s_timing.read_errors++;
        }
        if (last_tick_us != 0) {
            const uint32_t p = static_cast<uint32_t>(t0 - last_tick_us);
            if (p < s_timing.period_min_us) { s_timing.period_min_us = p; }
            if (p > s_timing.period_max_us) { s_timing.period_max_us = p; }
        }
        const uint32_t conv = static_cast<uint32_t>(t1 - t0);
        if (conv > s_timing.conv3_max_us) { s_timing.conv3_max_us = conv; }
        s_conv_sum_us += conv;
        s_conv_n++;
        s_timing.conv3_avg_us = static_cast<uint32_t>(s_conv_sum_us / s_conv_n);
        portEXIT_CRITICAL(&s_lock);

        last_tick_us = t0;
        disturbed = disturbed || err || (n > 1u);

        if (++row < WINDOW_ROWS) {
            continue;
        }
        /* Window complete: hand it over and continue in the other buffer, if the consumer has released it. */
        s_buf[cur].seq = seq++;
        s_buf[cur].t_end_ms = static_cast<uint32_t>(t1 / 1000);
        s_buf[cur].disturbed = disturbed;
        const uint8_t next = static_cast<uint8_t>(cur ^ 1u);
        if (!s_in_use[next]) {
            s_in_use[next] = true;
            const uint8_t done = cur;
            if (xQueueSend(s_ready_q, &done, 0) != pdTRUE) {
                s_in_use[done] = false;                         /* consumer queue full: window dropped */
                portENTER_CRITICAL(&s_lock);
                s_timing.dropped_windows++;
                portEXIT_CRITICAL(&s_lock);
            }
            cur = next;
        } else {
            portENTER_CRITICAL(&s_lock);
            s_timing.dropped_windows++;                         /* refill the same buffer */
            portEXIT_CRITICAL(&s_lock);
        }
        row = 0u;
        disturbed = false;
    }
}

}  // namespace

esp_err_t sampler_start(QueueHandle_t ready_q)
{
    if (ready_q == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    memset(s_buf, 0, sizeof(s_buf));
    s_timing = {};
    s_timing.period_min_us = UINT32_MAX;
    s_ready_q = ready_q;
    esp_err_t e = adc_setup();
    if (e != ESP_OK) {
        return e;
    }
    if (xTaskCreatePinnedToCore(sampler_task, "sampler", TASK_SAMPLER_STACK, nullptr, TASK_SAMPLER_PRIO, &s_task,
                                TASK_SAMPLER_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    s_started = true;
    return ESP_OK;
}

const RawWindow *sampler_window(uint8_t index)
{
    return (index < kBuffers) ? &s_buf[index] : nullptr;
}

void sampler_release(uint8_t index)
{
    if (index < kBuffers) {
        s_in_use[index] = false;
    }
}

const uint16_t *sampler_lut(void)
{
    return s_started ? s_lut : nullptr;
}

bool sampler_efuse_calibrated(void)
{
    return s_efuse;
}

void sampler_get_timing(SamplerTiming *out)
{
    if (out == nullptr) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    *out = s_timing;
    portEXIT_CRITICAL(&s_lock);
    if (out->period_min_us == UINT32_MAX) {
        out->period_min_us = 0u;
    }
}

void sampler_reset_timing(void)
{
    portENTER_CRITICAL(&s_lock);
    s_timing.period_min_us = UINT32_MAX;
    s_timing.period_max_us = 0u;
    s_timing.conv3_max_us = 0u;
    s_conv_sum_us = 0u;
    s_conv_n = 0u;
    portEXIT_CRITICAL(&s_lock);
}
