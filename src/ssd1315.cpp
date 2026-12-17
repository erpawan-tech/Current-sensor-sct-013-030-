#include "ssd1315.h"

#include <string.h>

#include "app_config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace {

constexpr uint8_t kCtrlCmd = 0x00u;    /* control byte: command stream */
constexpr uint8_t kCtrlData = 0x40u;   /* control byte: display data */
constexpr uint8_t kDisplayOn = 0xAFu;

/* [DS-OLED sec. 10, p.13-14] example initialisation, datasheet order; 0xAF (display on) is sent last by start(). */
const uint8_t kInitSeq[] = {
    0xAEu,              /* display off */
    0x00u,              /* lower column address */
    0x10u,              /* higher column address */
    0x40u,              /* display start line */
    0xB0u,              /* page address */
    0x81u, 0xB0u,       /* contrast */
    0xA1u,              /* segment remap */
    0xA4u,              /* display follows RAM */
    0xA6u,              /* normal, not inverted */
    0xA8u, 0x3Fu,       /* multiplex ratio 1/64 */
    0xC8u,              /* COM scan direction */
    0xD3u, 0x00u,       /* display offset */
    0xD5u, 0x90u,       /* oscillator / clock divide */
    0xD9u, 0x22u,       /* pre-charge period */
    0xDAu, 0x12u,       /* COM pins configuration */
    0xDBu, 0x30u,       /* VCOMH level */
    0x8Du, 0x14u        /* internal charge pump on (module has no external VCC) */
};

i2c_master_dev_handle_t s_dev = nullptr;
bool                    s_started = false;

esp_err_t send(uint8_t ctrl, const uint8_t *data, size_t len)
{
    uint8_t buf[1 + OLED_WIDTH];
    if (len > OLED_WIDTH) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = ctrl;
    memcpy(&buf[1], data, len);
    return i2c_master_transmit(s_dev, buf, len + 1u, I2C_TIMEOUT_MS);
}

}  // namespace

esp_err_t ssd1315_start(i2c_master_bus_handle_t bus)
{
    s_started = false;
    if (bus == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    if (i2c_master_probe(bus, OLED_I2C_ADDR, I2C_TIMEOUT_MS) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    if (s_dev == nullptr) {
        i2c_device_config_t cfg = {};
        cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
        cfg.device_address = OLED_I2C_ADDR;
        cfg.scl_speed_hz = I2C_FREQ_HZ;
        esp_err_t e = i2c_master_bus_add_device(bus, &cfg, &s_dev);
        if (e != ESP_OK) {
            s_dev = nullptr;
            return e;
        }
    }
    esp_err_t e = send(kCtrlCmd, kInitSeq, sizeof(kInitSeq));
    if (e != ESP_OK) {
        return e;
    }
    s_started = true;
    uint8_t zeros[OLED_WIDTH] = {};
    for (uint8_t p = 0; p < OLED_PAGES; ++p) {
        e = ssd1315_write_page(p, zeros);
        if (e != ESP_OK) {
            s_started = false;
            return e;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(OLED_POWER_ON_DELAY_MS));     /* [DS-OLED sec. 8.1 step 6] */
    e = send(kCtrlCmd, &kDisplayOn, 1u);
    if (e != ESP_OK) {
        s_started = false;
    }
    return e;
}

esp_err_t ssd1315_write_page(uint8_t page, const uint8_t *data128)
{
    if (!s_started) {
        return ESP_ERR_INVALID_STATE;
    }
    if (page >= OLED_PAGES || data128 == nullptr) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t addr[3] = {static_cast<uint8_t>(0xB0u | page), 0x00u, 0x10u};   /* page, column 0 */
    esp_err_t e = send(kCtrlCmd, addr, sizeof(addr));
    if (e != ESP_OK) {
        return e;
    }
    return send(kCtrlData, data128, OLED_WIDTH);
}

void ssd1315_reset(void)
{
    s_started = false;
}
