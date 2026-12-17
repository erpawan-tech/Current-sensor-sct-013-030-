/**
 * @file ssd1315.h
 * @brief Minimal SSD1315 driver for the DM-OLED096-636 module (128 x 64, I2C, 4-pin: GND, VCC, SCL, SDA).
 *
 * Init list: datasheet "Example application" (DM-OLED096-636 sec. 10), in the datasheet's order; the final
 * 'display on' is sent only after the RAM is cleared and 100 ms have passed (sec. 8.1).
 * I2C framing: control byte 0x00 = command stream, 0x40 = display data, page addressing (0xB0 | page, column low /
 * high nibble). This is the SSD1306-family convention; the module datasheet refers to the controller datasheet for it.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "driver/i2c_master.h"
#include "esp_err.h"

/**
 * @brief Probe the address, send the init list, clear the display RAM, wait 100 ms, switch the display on.
 * @param bus initialised I2C master bus.
 * @return ESP_OK; ESP_ERR_NOT_FOUND if nothing answers at OLED_I2C_ADDR; another ESP-IDF error on a bus failure.
 */
esp_err_t ssd1315_start(i2c_master_bus_handle_t bus);

/**
 * @brief Send one 128-byte page (8 pixel rows; bit 0 = top row) to page 0..7.
 * @return ESP_ERR_INVALID_STATE before a successful start, ESP_ERR_INVALID_ARG for a bad page/null data.
 */
esp_err_t ssd1315_write_page(uint8_t page, const uint8_t *data128);

/** @brief Forget the device (after a bus error); ssd1315_start() must be called again. */
void ssd1315_reset(void);
