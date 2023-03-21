// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix

#pragma once

#include <Arduino.h>

// ============================================================================
// MorseMatrix ESP32-WROOM-32E Hardware Pinout (Matches KiCad PCB Rev 1.0)
// Safe GPIO selection: zero strapping-pin conflicts, ADC1-only battery sense.
// ============================================================================

// Two Front-Panel Tactile Morse Keys (Active-LOW, 10k ext pull-up + 100nF RC + TVS ESD)
constexpr uint8_t PIN_BTN_DOT       = 32;  // Front Left  — DOT  (.) / Hold 1.1s = Backspace
constexpr uint8_t PIN_BTN_DASH      = 33;  // Front Right — DASH (-) / Hold 1.4s = Silent toggle
                                           // Chord (DOT + DASH together) = Encrypt & Send!

// 0.96" SSD1306 I2C OLED Display (128x64, address 0x3C)
constexpr uint8_t PIN_OLED_SDA      = 21;  // 4.7k pull-up to 3V3
constexpr uint8_t PIN_OLED_SCL      = 22;  // 4.7k pull-up to 3V3
constexpr uint8_t OLED_I2C_ADDR     = 0x3C;
constexpr uint8_t OLED_WIDTH        = 128;
constexpr uint8_t OLED_HEIGHT       = 64;

// Audio & Haptic Transducers (Low-side MMBT2222A NPN drivers with 1k base resistors)
constexpr uint8_t PIN_BUZZER        = 25;  // Piezo buzzer (PWM sidetone & RX playback)
constexpr uint8_t PIN_HAPTIC        = 26;  // 10mm coin vibration motor (silent Morse pulses)

// Status RGB LED (WS2812B-2020 with 330 Ohm series resistor)
constexpr uint8_t PIN_NEOPIXEL      = 27;

// LiPo Battery Voltage Sense (100k / 100k voltage divider -> ADC1_CH6)
constexpr uint8_t PIN_VBAT_ADC      = 34;  // Safe with BLE active (ADC1, never ADC2)

// ============================================================================
// Node Identity Defaults
// ============================================================================
#ifndef MORSEMATRIX_NODE_NAME
#define MORSEMATRIX_NODE_NAME "ALPHA"
#endif

#ifndef MORSEMATRIX_SIDETONE_HZ
#define MORSEMATRIX_SIDETONE_HZ 750
#endif

// ============================================================================
// MorseMatrix BLE Mesh GATT Service & Characteristic UUIDs
// ============================================================================
constexpr const char* MORSEMATRIX_SERVICE_UUID        = "6E400001-9B5C-4D8E-A12F-3C7D5E8F9A01";
constexpr const char* MORSEMATRIX_CHARACTERISTIC_UUID = "6E400002-9B5C-4D8E-A12F-3C7D5E8F9A01";

// ============================================================================
// Morse & Button Timing Constants
// ============================================================================
constexpr uint32_t BTN_DEBOUNCE_MS      = 22;
constexpr uint32_t CHORD_WINDOW_MS      = 120;   // Simultaneous DOT+DASH press triggers SEND
constexpr uint32_t LONG_PRESS_BKSP_MS   = 1100;  // Hold DOT for Backspace
constexpr uint32_t LONG_PRESS_MUTE_MS   = 1400;  // Hold DASH to toggle Silent/Haptic mode
constexpr uint32_t CHAR_COMMIT_GAP_MS   = 700;   // Auto-commit current Morse letter
constexpr uint32_t WORD_SPACE_GAP_MS    = 1700;  // Auto-insert word separator '/'
constexpr uint8_t  DEFAULT_WPM          = 15;    // 15 WPM => 80ms dot unit
constexpr uint32_t DOT_UNIT_MS          = 1200 / DEFAULT_WPM;
