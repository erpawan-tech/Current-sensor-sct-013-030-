/**
 * @file oled_view.h
 * @brief OLED task: renders the three currents, the bias levels and the frequency on the 128 x 64 display.
 *
 * Screen (21 characters x 8 rows, 5x7 font in a 6x8 cell):
 * @code
 *   SCT-013-030 CURRENT
 *
 *   R   4.52 A  OK         '~' before the value = gain not calibrated (datasheet ratio, indicative)
 *   Y ~ 0.61 A  NCAL       right column = most important flag of the channel
 *   B  --.-- A  NOCT       '--.--' = no usable value (settling, CT missing, bias wrong, disturbed)
 *
 *   BIAS 1652 1650 1648    DC level at each ADC pin in mV (healthy: 1400-1800)
 *   F 50.0HZ  UP 1234S     frequency (from any channel with current) and uptime
 * @endcode
 * The display is optional: if it does not answer, the task re-tries every OLED_RETRY_MS; measurement is unaffected.
 */
#pragma once

#include "esp_err.h"

/** @brief Initialise the I2C bus (SDA IO1, SCL IO2) and start the OLED task on core 0. */
esp_err_t oled_view_start(void);

/** @brief true while the display is detected and being refreshed. */
bool oled_view_present(void);
