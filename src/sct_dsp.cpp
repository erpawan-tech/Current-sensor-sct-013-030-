#include "sct_dsp.h"

#include <math.h>

namespace dsp {

namespace {

constexpr uint16_t kMask = 0x0FFFu;

inline float mv_at(const uint16_t *raw, size_t i, size_t stride, const uint16_t *lut)
{
    return static_cast<float>(lut[raw[i * stride] & kMask]);
}

}  // namespace

float mean_mv(const uint16_t *raw, size_t n, size_t stride, const uint16_t *lut)
{
    if (raw == nullptr || lut == nullptr || n == 0u || stride == 0u) {
        return 0.0f;
    }
    double sum = 0.0;
    for (size_t i = 0; i < n; ++i) {
        sum += static_cast<double>(lut[raw[i * stride] & kMask]);
    }
    return static_cast<float>(sum / static_cast<double>(n));
}

Cycles find_cycles(const uint16_t *raw, size_t n, size_t stride, const uint16_t *lut, float mean_ref_mv, float hyst_mv,
                   float fs_hz, uint32_t min_crossings, float fmin_hz, float fmax_hz)
{
    Cycles out = {};
    if (raw == nullptr || lut == nullptr || n < 4u || stride == 0u || fs_hz <= 0.0f || min_crossings < 2u) {
        return out;
    }
    const float lo_thr = mean_ref_mv - hyst_mv * 0.5f;
    const float hi_thr = mean_ref_mv + hyst_mv * 0.5f;

    bool     armed = false;          /* the signal has been below the lower threshold */
    bool     have_first = false;
    double   first_pos = 0.0;
    double   last_pos = 0.0;
    uint32_t crossings = 0u;

    for (size_t i = 0; i < n; ++i) {
        const float x = mv_at(raw, i, stride, lut);
        if (!armed) {
            if (x < lo_thr) {
                armed = true;
            }
            continue;
        }
        if (x < hi_thr) {
            continue;
        }
        /* Above the upper threshold: walk back to the real mean crossing, then interpolate between the two samples
         * that straddle it. This gives the crossing time to a fraction of a sample. */
        size_t j = i;
        while (j > 0u && mv_at(raw, j - 1u, stride, lut) >= mean_ref_mv) {
            --j;
        }
        armed = false;
        if (j == 0u) {
            continue;
        }
        const float  a = mv_at(raw, j - 1u, stride, lut);
        const float  b = mv_at(raw, j, stride, lut);
        const double frac = (b > a) ? static_cast<double>(mean_ref_mv - a) / static_cast<double>(b - a) : 0.0;
        const double pos = static_cast<double>(j - 1u) + frac;
        if (!have_first) {
            first_pos = pos;
            have_first = true;
        }
        last_pos = pos;
        ++crossings;
    }

    if (crossings < min_crossings) {
        return out;
    }
    const uint32_t cycles = crossings - 1u;                 /* N crossings enclose N-1 whole cycles */
    const double   span = last_pos - first_pos;
    if (span <= 0.0) {
        return out;
    }
    const float freq = static_cast<float>(static_cast<double>(cycles) * static_cast<double>(fs_hz) / span);
    if (freq < fmin_hz || freq > fmax_hz) {
        return out;
    }
    out.valid = true;
    out.cycles = cycles;
    out.freq_hz = freq;
    out.first = static_cast<size_t>(ceil(first_pos));
    out.last = static_cast<size_t>(floor(last_pos));
    if (out.last > n) {
        out.last = n;
    }
    if (out.last <= out.first) {
        out = Cycles{};
    }
    return out;
}

Stats stats(const uint16_t *raw, size_t first, size_t last, size_t stride, const uint16_t *lut, float clip_mv,
            float warn_mv, uint16_t raw_fullscale)
{
    Stats s = {};
    if (raw == nullptr || lut == nullptr || last <= first || stride == 0u) {
        return s;
    }
    const size_t n = last - first;
    uint16_t rmin = 0xFFFFu;
    uint16_t rmax = 0u;
    double   sum = 0.0;
    float    hi = -1.0e9f;
    float    lo = 1.0e9f;
    for (size_t i = first; i < last; ++i) {
        const uint16_t r = static_cast<uint16_t>(raw[i * stride] & kMask);
        const float    v = static_cast<float>(lut[r]);
        if (r < rmin) { rmin = r; }
        if (r > rmax) { rmax = r; }
        sum += static_cast<double>(v);
        if (v > hi) { hi = v; }
        if (v < lo) { lo = v; }
    }
    const double mean = sum / static_cast<double>(n);
    double sq = 0.0;
    for (size_t i = first; i < last; ++i) {
        const double d = static_cast<double>(lut[raw[i * stride] & kMask]) - mean;
        sq += d * d;
    }
    s.samples = n;
    s.raw_min = rmin;
    s.raw_max = rmax;
    s.mean_mv = static_cast<float>(mean);
    s.rms_ac_mv = static_cast<float>(sqrt(sq / static_cast<double>(n)));
    s.peak_hi_mv = hi;
    s.peak_lo_mv = lo;
    s.clipped = (hi >= clip_mv) || (rmin == 0u) || (rmax >= raw_fullscale);
    s.near_limit = (hi >= warn_mv);
    s.flat = (rmin == rmax);
    return s;
}

float remove_noise(float rms_mv, float noise_mv)
{
    const float d = rms_mv * rms_mv - noise_mv * noise_mv;
    return (d > 0.0f) ? sqrtf(d) : 0.0f;
}

}  // namespace dsp
