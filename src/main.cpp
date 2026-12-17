/**
 * @file main.cpp
 * @brief SCT-013-030 three-channel current monitor (ESP32-S3): start-up only.
 *
 * Order: NVS -> stored calibration -> sampler + measurement (core 1) -> OLED (core 0) -> serial console (core 0).
 */
#include "app_config.h"
#include "calibration.h"
#include "console.h"
#include "esp_log.h"
#include "esp_system.h"
#include "measurement.h"
#include "nvs_flash.h"
#include "oled_view.h"

static const char *TAG = "main";

extern "C" void app_main(void)
{
    ESP_LOGI(TAG, "SCT-013-030 current monitor v%s, reset reason %d", APP_VERSION, static_cast<int>(esp_reset_reason()));

    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_LOGW(TAG, "NVS partition reformatted: stored calibration lost");
        ESP_ERROR_CHECK(nvs_flash_erase());
        e = nvs_flash_init();
    }
    ESP_ERROR_CHECK(e);

    e = cal_init();
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "calibration not loaded (%s): all channels NOT calibrated", esp_err_to_name(e));
    }

    e = meas_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "measurement start failed: %s", esp_err_to_name(e));
    }

    e = oled_view_start();
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "OLED bus start failed: %s (measurement continues)", esp_err_to_name(e));
    }

    e = console_start();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "console start failed: %s", esp_err_to_name(e));
    }
}
