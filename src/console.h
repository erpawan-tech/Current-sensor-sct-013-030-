/**
 * @file console.h
 * @brief Serial service console on UART0 (115200 8N1, USB-UART adapter on the board's TX0/RX0 header).
 *
 * Commands (case-insensitive, one per line):
 *   help                     list commands
 *   status                   current, flags, bias and calibration state of R, Y, B
 *   diag                     raw ADC statistics and sampler timing
 *   log on | log off         one status line per second
 *   cal show                 stored calibration of every channel
 *   cal zero <r|y|b>         store the noise floor (CT clamped on NOTHING, or on a conductor with zero current)
 *   cal gain <r|y|b> <amps>  calibrate the gain against a clamp-meter reading (2.5-24 A, stable load)
 *   cal clear <r|y|b>        erase the calibration of one channel
 */
#pragma once

#include "esp_err.h"

/** @brief Install the UART0 driver and start the console task on core 0. */
esp_err_t console_start(void);
