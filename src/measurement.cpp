#include "measurement.h"

#include <math.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/task.h"
#include "sct_dsp.h"

namespace {

const char *TAG = "meas";

QueueHandle_t s_ready_q = nullptr;
portMUX_TYPE  s_lock = portMUX_INITIALIZER_UNLOCKED;
MeasSnapshot  s_snap = {};
bool          s_have_disp[SCT_CHANNELS] = {false, false, false};

/* Capture state, guarded by s_lock */
CaptureState  s_cap_state = CAP_IDLE;
int           s_cap_ch = 0;
CalCapture    s_cap = {};

/** Process one channel of a window. */
ChannelResult process_channel(const RawWindow &w, size_t c, const uint16_t *lut, bool settling, const CalChannel &cal)
{
    ChannelResult r = {};
    const uint16_t *base = &w.raw[0][c];
    const size_t stride = SCT_CHANNELS;

    /* 1. DC level of the whole window, used as the reference for the zero crossings. */
    const float mean = dsp::mean_mv(base, WINDOW_ROWS, stride, lut);

    /* 2. Whole mains cycles. With no or a very small current there are no clean crossings: then the full window is
     *    used. 440 samples = exactly 11 cycles at 50.0 Hz, so the error stays small near 50 Hz. */
    const dsp::Cycles cy = dsp::find_cycles(base, WINDOW_ROWS, stride, lut, mean, static_cast<float>(FREQ_HYST_MV),
                                            static_cast<float>(SAMPLE_RATE_HZ), FREQ_MIN_CROSSINGS, FREQ_MIN_HZ,
                                            FREQ_MAX_HZ);
    size_t first = 0u;
    size_t last = WINDOW_ROWS;
    if (cy.valid) {
        first = cy.first;
        last = cy.last;
        r.freq_hz = cy.freq_hz;
    } else {
        r.flags |= MF_NO_FREQ;
    }

    /* 3. Statistics over the whole-cycle span. */
    const dsp::Stats st = dsp::stats(base, first, last, stride, lut, static_cast<float>(ADC_CLIP_MV),
                                     static_cast<float>(ADC_WARN_MV), static_cast<uint16_t>(ADC_RAW_FULLSCALE));
    r.bias_mv = st.mean_mv;
    r.peak_hi_mv = st.peak_hi_mv;
    r.peak_lo_mv = st.peak_lo_mv;
    r.raw_min = st.raw_min;
    r.raw_max = st.raw_max;
    r.samples = static_cast<uint32_t>(st.samples);

    /* 4. Stage 2: pin mV -> CT output mV (ratio 1.0 on this board). */
    r.rms_mv = st.rms_ac_mv / FE_RATIO_CURRENT;

    if (st.clipped) { r.flags |= MF_CLIPPED; }
    if (st.near_limit) { r.flags |= MF_NEAR_LIMIT; }
    if (st.flat) { r.flags |= MF_FLAT; }
    if (st.mean_mv < static_cast<float>(BIAS_MIN_MV) || st.mean_mv > static_cast<float>(BIAS_MAX_MV)) {
        r.flags |= MF_BIAS_BAD;
    }
    if (settling) { r.flags |= MF_SETTLING; }
    if (w.disturbed) { r.flags |= MF_DISTURBED; }

    /* 5. Stage 3: CT mV -> amps, noise floor removed in quadrature. */
    const float signal_mv = dsp::remove_noise(r.rms_mv, cal.noise_mv);
    if (cal.status == CAL_DONE) {
        r.amps = cal.gain_a_per_mv * signal_mv;
    } else {
        r.amps = CT_NOMINAL_A_PER_MV * signal_mv;
        r.flags |= MF_NOT_CAL;
    }
    r.valid = (cal.status == CAL_DONE) && !(r.flags & (MF_CLIPPED | MF_FLAT | MF_BIAS_BAD));
    return r;
}

/** Add one window of the capture channel to the running capture. */
void capture_add(const ChannelResult &r)
{
    if (r.flags & (MF_SETTLING | MF_DISTURBED)) {
        return;                                                     /* not a usable window: skip, do not count */
    }
    if (s_cap.count == 0u) {
        s_cap.min_mv = r.rms_mv;
        s_cap.max_mv = r.rms_mv;
        s_cap.bias_ok = true;
        s_cap.freq_ok = true;
    }
    s_cap.count++;
    s_cap.sum_mv += r.rms_mv;
    if (r.rms_mv < s_cap.min_mv) { s_cap.min_mv = r.rms_mv; }
    if (r.rms_mv > s_cap.max_mv) { s_cap.max_mv = r.rms_mv; }
    s_cap.clipped = s_cap.clipped || (r.flags & MF_CLIPPED);
    s_cap.bias_ok = s_cap.bias_ok && !(r.flags & MF_BIAS_BAD);
    s_cap.freq_ok = s_cap.freq_ok && !(r.flags & MF_NO_FREQ) && r.freq_hz >= CAL_FREQ_MIN_HZ &&
                    r.freq_hz <= CAL_FREQ_MAX_HZ;
    if (s_cap.count >= CAL_CAPTURE_WINDOWS) {
        s_cap_state = CAP_DONE;
    }
}

void meas_task(void *)
{
    const uint16_t *lut = sampler_lut();
    uint32_t windows = 0u;
    for (;;) {
        uint8_t idx = 0u;
        if (xQueueReceive(s_ready_q, &idx, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        const RawWindow *w = sampler_window(idx);
        if (w == nullptr) {
            continue;
        }
        const bool settling = w->t_end_ms < BIAS_SETTLE_MS;
        ChannelResult res[SCT_CHANNELS];
        for (size_t c = 0; c < SCT_CHANNELS; ++c) {
            res[c] = process_channel(*w, c, lut, settling, cal_get(static_cast<int>(c)));
        }
        const uint32_t seq = w->seq;
        const uint32_t t_ms = w->t_end_ms;
        sampler_release(idx);                                       /* buffer is free for the sampler again */
        ++windows;

        portENTER_CRITICAL(&s_lock);
        for (size_t c = 0; c < SCT_CHANNELS; ++c) {
            /* Display-only smoothing; the raw value of the window stays in `amps`. */
            const bool usable = !(res[c].flags & (MF_SETTLING | MF_DISTURBED | MF_FLAT)) && isfinite(res[c].amps);
            if (usable) {
                res[c].amps_disp = s_have_disp[c]
                    ? s_snap.ch[c].amps_disp + DISPLAY_FILTER_ALPHA * (res[c].amps - s_snap.ch[c].amps_disp)
                    : res[c].amps;
                s_have_disp[c] = true;
            } else {
                res[c].amps_disp = s_snap.ch[c].amps_disp;
            }
            s_snap.ch[c] = res[c];
        }
        s_snap.window_seq = seq;
        s_snap.t_ms = t_ms;
        s_snap.windows = windows;
        if (s_cap_state == CAP_RUNNING) {
            capture_add(res[s_cap_ch]);
        }
        portEXIT_CRITICAL(&s_lock);
    }
}

}  // namespace

esp_err_t meas_start(void)
{
    if (s_ready_q != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    s_ready_q = xQueueCreate(1, sizeof(uint8_t));
    if (s_ready_q == nullptr) {
        return ESP_ERR_NO_MEM;
    }
    esp_err_t e = sampler_start(s_ready_q);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "sampler start failed: %s", esp_err_to_name(e));
        return e;
    }
    if (xTaskCreatePinnedToCore(meas_task, "meas", TASK_MEAS_STACK, nullptr, TASK_MEAS_PRIO, nullptr,
                                TASK_MEAS_CORE) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void meas_get(MeasSnapshot *out)
{
    if (out == nullptr) {
        return;
    }
    portENTER_CRITICAL(&s_lock);
    *out = s_snap;
    portEXIT_CRITICAL(&s_lock);
}

bool meas_capture_start(int ch)
{
    if (ch < 0 || ch >= static_cast<int>(SCT_CHANNELS)) {
        return false;
    }
    portENTER_CRITICAL(&s_lock);
    s_cap = CalCapture{};
    s_cap_ch = ch;
    s_cap_state = CAP_RUNNING;
    portEXIT_CRITICAL(&s_lock);
    return true;
}

CaptureState meas_capture_take(CalCapture *out)
{
    portENTER_CRITICAL(&s_lock);
    const CaptureState st = s_cap_state;
    if (st == CAP_DONE) {
        if (out != nullptr) {
            *out = s_cap;
        }
        s_cap_state = CAP_IDLE;
    }
    portEXIT_CRITICAL(&s_lock);
    return st;
}

void meas_capture_cancel(void)
{
    portENTER_CRITICAL(&s_lock);
    s_cap_state = CAP_IDLE;
    portEXIT_CRITICAL(&s_lock);
}

const char *meas_flag_text(uint16_t f)
{
    if (f & MF_SETTLING)  { return "WAIT"; }
    if (f & MF_FLAT)      { return "NOCT"; }
    if (f & MF_BIAS_BAD)  { return "BIAS"; }
    if (f & MF_CLIPPED)   { return "CLIP"; }
    if (f & MF_DISTURBED) { return "DIST"; }
    if (f & MF_NEAR_LIMIT){ return "HIGH"; }
    if (f & MF_NOT_CAL)   { return "NCAL"; }
    return "OK";
}
