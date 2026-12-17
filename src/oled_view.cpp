#include "oled_view.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "app_config.h"
#include "driver/i2c_master.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "measurement.h"
#include "ssd1315.h"

namespace {

const char *TAG = "oled";
constexpr unsigned kCols = 21u;          /* 128 px / 6 px per cell */
constexpr unsigned kCellW = 6u;

/* Classic 5x7 font, ASCII 0x20..0x5F, 5 column bytes per glyph, bit 0 = top pixel row. */
const uint8_t kFont[64][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7F, 0x14, 0x7F, 0x14},
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62}, {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00},
    {0x00, 0x1C, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1C, 0x00}, {0x14, 0x08, 0x3E, 0x08, 0x14}, {0x08, 0x08, 0x3E, 0x08, 0x08},
    {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00}, {0x20, 0x10, 0x08, 0x04, 0x02},
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31},
    {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03},
    {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x00, 0x36, 0x36, 0x00, 0x00}, {0x00, 0x56, 0x36, 0x00, 0x00},
    {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14}, {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06},
    {0x32, 0x49, 0x79, 0x41, 0x3E}, {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22},
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01}, {0x3E, 0x41, 0x49, 0x49, 0x7A},
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00}, {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41},
    {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E},
    {0x7F, 0x09, 0x09, 0x09, 0x06}, {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31},
    {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F},
    {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}, {0x00, 0x7F, 0x41, 0x41, 0x00},
    {0x02, 0x04, 0x08, 0x10, 0x20}, {0x00, 0x41, 0x41, 0x7F, 0x00}, {0x04, 0x02, 0x01, 0x02, 0x04}, {0x40, 0x40, 0x40, 0x40, 0x40},
};
const uint8_t kTilde[5] = {0x08, 0x04, 0x08, 0x10, 0x08};   /* '~' = not calibrated */

i2c_master_bus_handle_t s_bus = nullptr;
volatile bool           s_present = false;
uint8_t                 s_fb[OLED_PAGES][OLED_WIDTH];
char                    s_text[OLED_PAGES][kCols + 1u];

const uint8_t *glyph(char ch)
{
    unsigned c = static_cast<unsigned char>(ch);
    if (c == '~') {
        return kTilde;
    }
    if (c >= 'a' && c <= 'z') {
        c -= 'a' - 'A';
    }
    if (c < 0x20u || c > 0x5Fu) {
        c = '?';
    }
    return kFont[c - 0x20u];
}

void render_row(unsigned page, const char *text)
{
    memset(s_fb[page], 0, OLED_WIDTH);
    for (unsigned c = 0; c < kCols && text[c] != '\0'; ++c) {
        memcpy(&s_fb[page][c * kCellW], glyph(text[c]), 5u);
    }
}

/** Build the eight text rows from the latest measurement snapshot. */
void build_text(const MeasSnapshot &m)
{
    static const char kName[SCT_CHANNELS] = {'R', 'Y', 'B'};
    memset(s_text, 0, sizeof(s_text));
    snprintf(s_text[0], kCols + 1u, "SCT-013-030 CURRENT");

    float freq = 0.0f;
    for (size_t c = 0; c < SCT_CHANNELS; ++c) {
        const ChannelResult &r = m.ch[c];
        const bool unusable = (r.flags & (MF_SETTLING | MF_FLAT | MF_BIAS_BAD | MF_DISTURBED)) || !isfinite(r.amps_disp) ||
                              r.amps_disp < 0.0f || r.amps_disp > 99.99f;
        const char mark = (r.flags & MF_NOT_CAL) ? '~' : ' ';
        if (unusable) {
            snprintf(s_text[2 + c], kCols + 1u, "%c  --.-- A  %s", kName[c], meas_flag_text(r.flags));
        } else {
            const float a = (r.amps_disp < OLED_ZERO_BELOW_A) ? 0.0f : r.amps_disp;
            snprintf(s_text[2 + c], kCols + 1u, "%c %c%5.2f A  %s", kName[c], mark, static_cast<double>(a),
                     meas_flag_text(r.flags));
        }
        if (freq == 0.0f && !(r.flags & MF_NO_FREQ)) {
            freq = r.freq_hz;
        }
    }
    snprintf(s_text[6], kCols + 1u, "BIAS %4u %4u %4u", static_cast<unsigned>(m.ch[0].bias_mv + 0.5f),
             static_cast<unsigned>(m.ch[1].bias_mv + 0.5f), static_cast<unsigned>(m.ch[2].bias_mv + 0.5f));
    const unsigned up_s = static_cast<unsigned>(esp_timer_get_time() / 1000000);
    if (freq > 0.0f) {
        snprintf(s_text[7], kCols + 1u, "F %4.1fHZ  UP %uS", static_cast<double>(freq), up_s);
    } else {
        snprintf(s_text[7], kCols + 1u, "F --.-HZ  UP %uS", up_s);
    }
}

void oled_task(void *)
{
    uint32_t next_try_ms = 0u;
    for (;;) {
        const uint32_t now_ms = static_cast<uint32_t>(esp_timer_get_time() / 1000);
        if (!s_present) {
            if (now_ms >= next_try_ms) {
                const esp_err_t e = ssd1315_start(s_bus);
                if (e == ESP_OK) {
                    s_present = true;
                    ESP_LOGI(TAG, "display found at 0x%02X", OLED_I2C_ADDR);
                } else {
                    next_try_ms = now_ms + OLED_RETRY_MS;
                    ESP_LOGW(TAG, "display not available (%s), retry in %u s", esp_err_to_name(e),
                             static_cast<unsigned>(OLED_RETRY_MS / 1000u));
                }
            }
        } else {
            MeasSnapshot m;
            meas_get(&m);
            build_text(m);
            for (unsigned p = 0; p < OLED_PAGES && s_present; ++p) {
                render_row(p, s_text[p]);
                if (ssd1315_write_page(static_cast<uint8_t>(p), s_fb[p]) != ESP_OK) {
                    s_present = false;                          /* bus error or display unplugged: re-initialise */
                    ssd1315_reset();
                    next_try_ms = now_ms + OLED_RETRY_MS;
                    ESP_LOGW(TAG, "display write failed, re-initialising");
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(OLED_REFRESH_MS));
    }
}

}  // namespace

esp_err_t oled_view_start(void)
{
    if (s_bus != nullptr) {
        return ESP_ERR_INVALID_STATE;
    }
    i2c_master_bus_config_t bcfg = {};
    bcfg.i2c_port = I2C_NUM_0;
    bcfg.sda_io_num = static_cast<gpio_num_t>(PIN_I2C_SDA);
    bcfg.scl_io_num = static_cast<gpio_num_t>(PIN_I2C_SCL);
    bcfg.clk_source = I2C_CLK_SRC_DEFAULT;
    bcfg.glitch_ignore_cnt = 7;
    bcfg.flags.enable_internal_pullup = false;          /* the board has 4.7 k pull-ups */
    esp_err_t e = i2c_new_master_bus(&bcfg, &s_bus);
    if (e != ESP_OK) {
        s_bus = nullptr;
        return e;
    }
    if (xTaskCreatePinnedToCore(oled_task, "oled", TASK_OLED_STACK, nullptr, TASK_OLED_PRIO, nullptr, 0) != pdPASS) {
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool oled_view_present(void)
{
    return s_present;
}
