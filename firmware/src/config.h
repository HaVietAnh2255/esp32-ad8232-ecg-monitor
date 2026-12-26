// ===== Cấu hình chân và thông số chung =====
#pragma once
#include <stdint.h>

// --- AD8232 ---
constexpr int ECG_PIN  = 1;    // OUTPUT (ADC1_CH0)
constexpr int LO_P_PIN = 2;    // LO+
constexpr int LO_N_PIN = 7;    // LO-

// --- LED RGB catot chung (chân K -> GND, mỗi màu qua điện trở 220 ohm) ---
constexpr int LED_R_PIN = 15;
constexpr int LED_G_PIN = 16;
constexpr int LED_B_PIN = 17;

// --- Nút bấm: 1 chân -> GPIO5, chân kia -> GND (dùng điện trở kéo lên bên trong) ---
constexpr int BTN_PIN = 5;

// --- TFT ST7789: chân khai báo trong platformio.ini (TFT_eSPI đọc từ build_flags) ---

// --- Lấy mẫu ---
constexpr uint32_t FS = 250;          // Hz
constexpr int OVERSAMPLE = 4;         // trung bình 4 lần đọc ADC mỗi mẫu

// --- Gửi Serial dạng idx,raw,mV,leadoff như bản cũ (phần mềm desktop đọc được) ---
// Đặt 0 để Serial Monitor chỉ hiện log kết nối WiFi/MQTT cho dễ đọc
#define SERIAL_STREAM 0

// --- Ngưỡng cảnh báo mặc định (chỉnh được từ Dashboard, lưu vào flash) ---
constexpr int   DEFAULT_HR_LOW  = 50;
constexpr int   DEFAULT_HR_HIGH = 120;
constexpr int   ALERT_HOLD_SEC  = 10;     // điều kiện phải kéo dài 10 s mới báo
constexpr int   ALERT_CLEAR_SEC = 3;      // bình thường lại 3 s thì hết báo
constexpr float IRREG_CV        = 0.15f;  // R-R lệch >15% -> nghi nhịp không đều
