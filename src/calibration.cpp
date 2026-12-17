#include "calibration.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"

namespace {

const char *TAG = "cal";
const char *kNamespace = "sctcal";
const char *kKey = "rec";
constexpr uint32_t kMagic = 0x53435443u;   /* "SCTC" */
constexpr uint16_t kVersion = 1u;

/** Stored record. The CRC covers every byte before it. */
struct Record {
    uint32_t   magic;
    uint16_t   version;
    uint16_t   reserved;
    CalChannel ch[SCT_CHANNELS];
    uint16_t   crc;
};

Record       s_rec = {};
portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;

bool valid_ch(int ch)
{
    return ch >= 0 && ch < static_cast<int>(SCT_CHANNELS);
}

bool gain_in_limits(float g)
{
    const float lo = CT_NOMINAL_A_PER_MV * (1.0f - CAL_GAIN_TOL_PCT / 100.0f);
    const float hi = CT_NOMINAL_A_PER_MV * (1.0f + CAL_GAIN_TOL_PCT / 100.0f);
    return isfinite(g) && g >= lo && g <= hi;
}

uint16_t record_crc(const Record &r)
{
    return cal_crc16(reinterpret_cast<const uint8_t *>(&r), static_cast<uint32_t>(offsetof(Record, crc)));
}

/** Every field must be finite and inside its limits, otherwise the whole record is rejected. */
bool record_valid(const Record &r)
{
    if (r.magic != kMagic || r.version != kVersion || r.crc != record_crc(r)) {
        return false;
    }
    for (size_t i = 0; i < SCT_CHANNELS; ++i) {
        const CalChannel &c = r.ch[i];
        if (c.status > CAL_DONE || !isfinite(c.noise_mv) || c.noise_mv < 0.0f || c.noise_mv > CAL_NOISE_MAX_MV) {
            return false;
        }
        if (c.status == CAL_DONE && !gain_in_limits(c.gain_a_per_mv)) {
            return false;
        }
    }
    return true;
}

/** Write the candidate, read it back, compare. Only then is it copied into RAM. */
CalReject store(Record cand)
{
    cand.magic = kMagic;
    cand.version = kVersion;
    cand.reserved = 0u;
    cand.crc = record_crc(cand);

    nvs_handle_t h;
    if (nvs_open(kNamespace, NVS_READWRITE, &h) != ESP_OK) {
        return CAL_REJ_STORE;
    }
    esp_err_t e = nvs_set_blob(h, kKey, &cand, sizeof(cand));
    if (e == ESP_OK) {
        e = nvs_commit(h);
    }
    Record back = {};
    size_t len = sizeof(back);
    if (e == ESP_OK) {
        e = nvs_get_blob(h, kKey, &back, &len);
    }
    nvs_close(h);
    if (e != ESP_OK || len != sizeof(back) || memcmp(&back, &cand, sizeof(cand)) != 0 || !record_valid(back)) {
        ESP_LOGE(TAG, "store failed (%s): previous calibration kept", esp_err_to_name(e));
        return CAL_REJ_STORE;
    }
    portENTER_CRITICAL(&s_lock);
    s_rec = cand;
    portEXIT_CRITICAL(&s_lock);
    return CAL_OK;
}

Record snapshot()
{
    portENTER_CRITICAL(&s_lock);
    Record r = s_rec;
    portEXIT_CRITICAL(&s_lock);
    return r;
}

float capture_mean(const CalCapture *c)
{
    return c->sum_mv / static_cast<float>(c->count);
}

float capture_spread_pct(const CalCapture *c)
{
    const float m = capture_mean(c);
    return (m > 0.0f) ? (c->max_mv - c->min_mv) / m * 100.0f : 1000.0f;
}

}  // namespace

uint16_t cal_crc16(const uint8_t *data, uint32_t len)
{
    uint16_t crc = 0xFFFFu;
    for (uint32_t i = 0; i < len; ++i) {
        crc = static_cast<uint16_t>(crc ^ (static_cast<uint16_t>(data[i]) << 8));
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 0x8000u) ? static_cast<uint16_t>((crc << 1) ^ 0x1021u) : static_cast<uint16_t>(crc << 1);
        }
    }
    return crc;
}

esp_err_t cal_init(void)
{
    Record r = {};
    nvs_handle_t h;
    esp_err_t e = nvs_open(kNamespace, NVS_READONLY, &h);
    if (e == ESP_OK) {
        size_t len = sizeof(r);
        e = nvs_get_blob(h, kKey, &r, &len);
        nvs_close(h);
        if (e == ESP_OK && (len != sizeof(r) || !record_valid(r))) {
            ESP_LOGW(TAG, "stored calibration invalid (size/CRC/limits): all channels NOT calibrated");
            r = {};
            e = ESP_ERR_INVALID_CRC;
        }
    }
    if (e != ESP_OK) {
        r = {};
    }
    portENTER_CRITICAL(&s_lock);
    s_rec = r;
    portEXIT_CRITICAL(&s_lock);
    return (e == ESP_ERR_NVS_NOT_FOUND) ? ESP_OK : e;
}

CalChannel cal_get(int ch)
{
    CalChannel c = {};
    if (valid_ch(ch)) {
        portENTER_CRITICAL(&s_lock);
        c = s_rec.ch[ch];
        portEXIT_CRITICAL(&s_lock);
    }
    return c;
}

const char *cal_reject_text(CalReject r)
{
    switch (r) {
        case CAL_OK:             return "ok";
        case CAL_REJ_NO_DATA:    return "not enough valid windows (signal missing, settling or disturbed)";
        case CAL_REJ_REF_RANGE:  return "reference outside 2.5-24 A";
        case CAL_REJ_SIGNAL_LOW: return "signal too small (< 76 mV rms at the pin)";
        case CAL_REJ_CLIPPED:    return "signal clipped at the ADC limit";
        case CAL_REJ_BIAS:       return "DC bias outside 1400-1800 mV";
        case CAL_REJ_FREQ:       return "frequency outside 47.5-52.5 Hz or not found";
        case CAL_REJ_UNSTABLE:   return "current not stable (> 2 % spread)";
        case CAL_REJ_GAIN_RANGE: return "gain not within +/-10 % of 0.030 A/mV (wrong CT model or wiring?)";
        case CAL_REJ_NOISE_HIGH: return "noise above 7.5 mV: remove the CT from the conductor";
        case CAL_REJ_STORE:      return "flash write/read-back failed, previous calibration kept";
    }
    return "?";
}

CalReject cal_compute_noise(const CalCapture *c, float *noise_mv_out)
{
    if (c == nullptr || noise_mv_out == nullptr || c->count < CAL_CAPTURE_WINDOWS) {
        return CAL_REJ_NO_DATA;
    }
    const float mean = capture_mean(c);
    if (!isfinite(mean)) {
        return CAL_REJ_NO_DATA;
    }
    if (mean > CAL_NOISE_MAX_MV) {
        return CAL_REJ_NOISE_HIGH;
    }
    if (capture_spread_pct(c) > CAL_NOISE_SPREAD_MAX_PCT && mean > 1.0f) {
        return CAL_REJ_UNSTABLE;
    }
    *noise_mv_out = mean;
    return CAL_OK;
}

CalReject cal_compute_gain(const CalCapture *c, float ref_a, float *gain_out)
{
    if (c == nullptr || gain_out == nullptr || c->count < CAL_CAPTURE_WINDOWS) {
        return CAL_REJ_NO_DATA;
    }
    if (!isfinite(ref_a) || ref_a < CAL_REF_I_MIN || ref_a > CAL_REF_I_MAX) {
        return CAL_REJ_REF_RANGE;
    }
    const float mean = capture_mean(c);
    if (!isfinite(mean) || mean < CAL_MIN_SIGNAL_MV) {
        return CAL_REJ_SIGNAL_LOW;
    }
    if (c->clipped) {
        return CAL_REJ_CLIPPED;
    }
    if (!c->bias_ok) {
        return CAL_REJ_BIAS;
    }
    if (!c->freq_ok) {
        return CAL_REJ_FREQ;
    }
    if (capture_spread_pct(c) > CAL_STABILITY_PCT) {
        return CAL_REJ_UNSTABLE;
    }
    const float gain = ref_a / mean;
    if (!gain_in_limits(gain)) {
        return CAL_REJ_GAIN_RANGE;
    }
    *gain_out = gain;
    return CAL_OK;
}

CalReject cal_apply_noise(int ch, float noise_mv)
{
    if (!valid_ch(ch) || !isfinite(noise_mv) || noise_mv < 0.0f || noise_mv > CAL_NOISE_MAX_MV) {
        return CAL_REJ_NOISE_HIGH;
    }
    Record r = snapshot();
    r.ch[ch].noise_mv = noise_mv;
    if (r.ch[ch].status == CAL_NONE) {
        r.ch[ch].status = CAL_ZERO_ONLY;
    }
    return store(r);
}

CalReject cal_apply_gain(int ch, float gain, float ref_a, float meas_mv)
{
    if (!valid_ch(ch) || !gain_in_limits(gain)) {
        return CAL_REJ_GAIN_RANGE;
    }
    Record r = snapshot();
    r.ch[ch].status = CAL_DONE;
    r.ch[ch].gain_a_per_mv = gain;
    r.ch[ch].ref_a = ref_a;
    r.ch[ch].meas_mv = meas_mv;
    return store(r);
}

CalReject cal_clear(int ch)
{
    if (!valid_ch(ch)) {
        return CAL_REJ_NO_DATA;
    }
    Record r = snapshot();
    r.ch[ch] = CalChannel{};
    return store(r);
}
