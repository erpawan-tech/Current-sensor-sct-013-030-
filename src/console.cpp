#include "console.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "adc_sampler.h"
#include "app_config.h"
#include "calibration.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "measurement.h"
#include "oled_view.h"

namespace {

constexpr uart_port_t kUart = UART_NUM_0;
constexpr size_t      kLineMax = 64u;
const char            kName[SCT_CHANNELS] = {'R', 'Y', 'B'};

bool s_log = false;

const char *status_text(uint8_t s)
{
    switch (s) {
        case CAL_ZERO_ONLY: return "ZERO ONLY";
        case CAL_DONE:      return "CALIBRATED";
        default:            return "NOT CALIBRATED";
    }
}

int parse_ch(const char *t)
{
    if (t == nullptr || t[0] == '\0' || t[1] != '\0') {
        return -1;
    }
    switch (tolower(static_cast<unsigned char>(t[0]))) {
        case 'r': return 0;
        case 'y': return 1;
        case 'b': return 2;
        default:  return -1;
    }
}

void print_help()
{
    printf("commands:\n"
           "  status                   currents, flags, bias, calibration state\n"
           "  diag                     raw ADC statistics and sampler timing\n"
           "  log on | log off         one status line per second\n"
           "  cal show                 stored calibration\n"
           "  cal zero <r|y|b>         store noise floor (no current through the CT)\n"
           "  cal gain <r|y|b> <amps>  calibrate against a clamp meter (2.5-24 A, stable load)\n"
           "  cal clear <r|y|b>        erase one channel's calibration\n");
}

void print_status()
{
    MeasSnapshot m;
    meas_get(&m);
    printf("window %lu  t=%lu ms  oled=%s\n", static_cast<unsigned long>(m.window_seq),
           static_cast<unsigned long>(m.t_ms), oled_view_present() ? "yes" : "no");
    printf("ch  amps     rms_mV   bias_mV  freq_Hz  flags  state\n");
    for (size_t c = 0; c < SCT_CHANNELS; ++c) {
        const ChannelResult &r = m.ch[c];
        const CalChannel cal = cal_get(static_cast<int>(c));
        printf("%c  %7.3f  %7.2f  %7.1f  %6.2f   0x%02X   %s%s\n", kName[c], static_cast<double>(r.amps),
               static_cast<double>(r.rms_mv), static_cast<double>(r.bias_mv), static_cast<double>(r.freq_hz),
               r.flags, meas_flag_text(r.flags), (cal.status == CAL_DONE) ? "" : " (indicative, datasheet gain)");
    }
}

void print_diag()
{
    MeasSnapshot m;
    meas_get(&m);
    for (size_t c = 0; c < SCT_CHANNELS; ++c) {
        const ChannelResult &r = m.ch[c];
        printf("%c raw %4u..%4u  peaks %7.1f..%7.1f mV  bias %7.1f mV  samples %lu\n", kName[c], r.raw_min, r.raw_max,
               static_cast<double>(r.peak_lo_mv), static_cast<double>(r.peak_hi_mv), static_cast<double>(r.bias_mv),
               static_cast<unsigned long>(r.samples));
    }
    SamplerTiming t;
    sampler_get_timing(&t);
    printf("sampler: ticks %lu missed %lu read_err %lu dropped_win %lu\n", static_cast<unsigned long>(t.ticks),
           static_cast<unsigned long>(t.missed_ticks), static_cast<unsigned long>(t.read_errors),
           static_cast<unsigned long>(t.dropped_windows));
    printf("period %lu..%lu us (nominal %u)  3 conversions avg %lu us max %lu us  eFuse ADC cal: %s\n",
           static_cast<unsigned long>(t.period_min_us), static_cast<unsigned long>(t.period_max_us),
           static_cast<unsigned>(SAMPLE_PERIOD_US), static_cast<unsigned long>(t.conv3_avg_us),
           static_cast<unsigned long>(t.conv3_max_us), sampler_efuse_calibrated() ? "yes" : "NO");
    sampler_reset_timing();
}

void print_cal()
{
    for (size_t c = 0; c < SCT_CHANNELS; ++c) {
        const CalChannel k = cal_get(static_cast<int>(c));
        printf("%c  %-14s gain %.6f A/mV  noise %.2f mV  ref %.3f A @ %.2f mV\n", kName[c], status_text(k.status),
               static_cast<double>(k.gain_a_per_mv), static_cast<double>(k.noise_mv), static_cast<double>(k.ref_a),
               static_cast<double>(k.meas_mv));
    }
    printf("datasheet gain %.4f A/mV, accepted %.4f..%.4f\n", static_cast<double>(CT_NOMINAL_A_PER_MV),
           static_cast<double>(CT_NOMINAL_A_PER_MV * (1.0f - CAL_GAIN_TOL_PCT / 100.0f)),
           static_cast<double>(CT_NOMINAL_A_PER_MV * (1.0f + CAL_GAIN_TOL_PCT / 100.0f)));
}

/** Run one capture and wait for it (about 2.2 s). Returns false on timeout. */
bool capture(int ch, CalCapture *out)
{
    printf("capturing %u windows on %c ...\n", static_cast<unsigned>(CAL_CAPTURE_WINDOWS), kName[ch]);
    meas_capture_start(ch);
    const int64_t deadline = esp_timer_get_time() + static_cast<int64_t>(CAL_CAPTURE_TIMEOUT_MS) * 1000;
    while (esp_timer_get_time() < deadline) {
        if (meas_capture_take(out) == CAP_DONE) {
            const float mean = out->sum_mv / static_cast<float>(out->count);
            printf("captured: mean %.2f mV  min %.2f  max %.2f  clipped %d  bias_ok %d  freq_ok %d\n",
                   static_cast<double>(mean), static_cast<double>(out->min_mv), static_cast<double>(out->max_mv),
                   out->clipped, out->bias_ok, out->freq_ok);
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    meas_capture_cancel();
    return false;
}

void cmd_cal(char *sub, char *arg1, char *arg2)
{
    if (sub == nullptr || strcmp(sub, "show") == 0) {
        print_cal();
        return;
    }
    const int ch = parse_ch(arg1);
    if (ch < 0) {
        printf("error: channel must be r, y or b\n");
        return;
    }
    if (strcmp(sub, "clear") == 0) {
        const CalReject r = cal_clear(ch);
        printf("%s: %s\n", r == CAL_OK ? "cleared" : "error", cal_reject_text(r));
        return;
    }
    CalCapture cap = {};
    if (strcmp(sub, "zero") == 0) {
        if (!capture(ch, &cap)) {
            printf("REFUSED: %s\n", cal_reject_text(CAL_REJ_NO_DATA));
            return;
        }
        float noise = 0.0f;
        CalReject r = cal_compute_noise(&cap, &noise);
        if (r == CAL_OK) {
            r = cal_apply_noise(ch, noise);
        }
        if (r == CAL_OK) {
            printf("OK: %c noise floor %.2f mV stored\n", kName[ch], static_cast<double>(noise));
        } else {
            printf("REFUSED: %s\n", cal_reject_text(r));
        }
        return;
    }
    if (strcmp(sub, "gain") == 0) {
        char *end = nullptr;
        const float ref = (arg2 != nullptr) ? strtof(arg2, &end) : 0.0f;
        if (arg2 == nullptr || end == arg2 || *end != '\0') {
            printf("usage: cal gain <r|y|b> <amps from the clamp meter>\n");
            return;
        }
        if (!capture(ch, &cap)) {
            printf("REFUSED: %s\n", cal_reject_text(CAL_REJ_NO_DATA));
            return;
        }
        float gain = 0.0f;
        CalReject r = cal_compute_gain(&cap, ref, &gain);
        const float mean = (cap.count > 0u) ? cap.sum_mv / static_cast<float>(cap.count) : 0.0f;
        if (r == CAL_OK) {
            r = cal_apply_gain(ch, gain, ref, mean);
        }
        if (r == CAL_OK) {
            printf("OK: %c gain %.6f A/mV (datasheet %.4f, deviation %+.2f %%) stored\n", kName[ch],
                   static_cast<double>(gain), static_cast<double>(CT_NOMINAL_A_PER_MV),
                   static_cast<double>((gain / CT_NOMINAL_A_PER_MV - 1.0f) * 100.0f));
        } else {
            printf("REFUSED: %s\n", cal_reject_text(r));
        }
        return;
    }
    printf("unknown cal command; type help\n");
}

void execute(char *line)
{
    for (char *p = line; *p != '\0'; ++p) {
        *p = static_cast<char>(tolower(static_cast<unsigned char>(*p)));
    }
    char *save = nullptr;
    char *cmd = strtok_r(line, " \t", &save);
    if (cmd == nullptr) {
        return;
    }
    char *a1 = strtok_r(nullptr, " \t", &save);
    char *a2 = strtok_r(nullptr, " \t", &save);
    char *a3 = strtok_r(nullptr, " \t", &save);
    if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "status") == 0) {
        print_status();
    } else if (strcmp(cmd, "diag") == 0) {
        print_diag();
    } else if (strcmp(cmd, "log") == 0) {
        s_log = (a1 != nullptr && strcmp(a1, "on") == 0);
        printf("log %s\n", s_log ? "on" : "off");
    } else if (strcmp(cmd, "cal") == 0) {
        cmd_cal(a1, a2, a3);
    } else {
        printf("unknown command '%s'; type help\n", cmd);
    }
}

void console_task(void *)
{
    char    line[kLineMax];
    size_t  len = 0u;
    int64_t next_log = 0;
    print_help();
    printf("> ");
    fflush(stdout);
    for (;;) {
        uint8_t ch = 0u;
        const int n = uart_read_bytes(kUart, &ch, 1u, pdMS_TO_TICKS(50));
        if (n == 1) {
            if (ch == '\r' || ch == '\n') {
                if (len > 0u) {
                    line[len] = '\0';
                    printf("\n");
                    execute(line);
                    len = 0u;
                    printf("> ");
                }
            } else if ((ch == 0x08u || ch == 0x7Fu) && len > 0u) {
                --len;
            } else if (ch >= 0x20u && ch < 0x7Fu && len < kLineMax - 1u) {
                line[len++] = static_cast<char>(ch);
                putchar(ch);                                    /* local echo */
            }
            fflush(stdout);
        }
        if (s_log && esp_timer_get_time() >= next_log) {
            next_log = esp_timer_get_time() + static_cast<int64_t>(LOG_PERIOD_MS) * 1000;
            MeasSnapshot m;
            meas_get(&m);
            printf("I R %.3f A [%s] Y %.3f A [%s] B %.3f A [%s]  bias %.0f/%.0f/%.0f mV\n",
                   static_cast<double>(m.ch[0].amps), meas_flag_text(m.ch[0].flags), static_cast<double>(m.ch[1].amps),
                   meas_flag_text(m.ch[1].flags), static_cast<double>(m.ch[2].amps), meas_flag_text(m.ch[2].flags),
                   static_cast<double>(m.ch[0].bias_mv), static_cast<double>(m.ch[1].bias_mv),
                   static_cast<double>(m.ch[2].bias_mv));
        }
    }
}

}  // namespace

esp_err_t console_start(void)
{
    esp_err_t e = uart_driver_install(kUart, 256, 0, 0, nullptr, 0);
    if (e != ESP_OK) {
        return e;
    }
    if (xTaskCreatePinnedToCore(console_task, "console", TASK_CONSOLE_STACK, nullptr, TASK_CONSOLE_PRIO, nullptr, 0) !=
        pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}
