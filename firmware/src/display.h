// ===== Màn hình TFT ST7789 320x240 nằm ngang =====
//  y 0..25   : thanh tiêu đề + ô trạng thái
//  y 28..185 : vùng sóng ECG kiểu sweep (1 cột = 4 mẫu -> 320 cột = 5,12 s)
//  y 188..239: BPM (số lớn) + R-R, SDNN, RMSSD
#pragma once
#include <TFT_eSPI.h>
#include "config.h"

class EcgDisplay {
 public:
  static constexpr int W = 320, H = 240;
  static constexpr int WAVE_Y = 28, WAVE_H = 158;
  static constexpr int INFO_Y = 188;
  static constexpr int GAP_PX = 16;          // khoảng trống trước nét vẽ (~0,25 s)
  static constexpr int GRID = 25;
  static constexpr int SPC = 4;              // số mẫu mỗi cột

  void begin() {
    tft_.init();
    tft_.setRotation(1);                     // nằm ngang. Nếu bị ngược đầu đổi thành 3
    tft_.fillScreen(TFT_BLACK);
    bgWave_ = tft_.color565(4, 18, 8);
    grid_   = tft_.color565(10, 60, 25);
    tft_.drawFastHLine(0, 26, W, TFT_DARKGREY);
    tft_.drawFastHLine(0, INFO_Y - 2, W, TFT_DARKGREY);
    tft_.setTextColor(TFT_WHITE, TFT_BLACK);
    tft_.setTextDatum(ML_DATUM);
    tft_.drawString("ECG", 6, 13, 2);
    showNet("WIFI...", TFT_ORANGE);
    for (int x = 0; x < W; x++) clearColumn(x);
    tft_.setTextColor(TFT_DARKGREY, TFT_BLACK);
    tft_.drawString("BPM", 112, INFO_Y + 40, 2);
    showStatus("KHOI DONG...", TFT_BLUE, TFT_WHITE);
    showMetrics(false, 0, 0, 0, 0, false);
  }

  // Nạp 1 mẫu đã lọc (mV). leadOff = true thì không vẽ sóng nhưng vẫn quét.
  void pushSample(float v, bool leadOff) {
    if (!leadOff) {
      if (v < cMin_) cMin_ = v;
      if (v > cMax_) cMax_ = v;
      cLast_ = v; cHas_ = true;
      if (v < sMin_) sMin_ = v;
      if (v > sMax_) sMax_ = v;
    }
    if (++inCol_ < SPC) return;

    // đủ 4 mẫu -> vẽ 1 cột
    if (cHas_) {
      int yMin = toY(cMax_), yMax = toY(cMin_), yLast = toY(cLast_);
      if (prevY_ >= 0 && col_ > 0) tft_.drawLine(col_ - 1, prevY_, col_, yLast, TFT_GREEN);
      tft_.drawFastVLine(col_, yMin, yMax - yMin + 1, TFT_GREEN);
      prevY_ = yLast;
    } else {
      prevY_ = -1;
    }
    inCol_ = 0; cHas_ = false; cMin_ = 1e9f; cMax_ = -1e9f;

    col_ = (col_ + 1) % W;
    clearColumn((col_ + GAP_PX) % W);
    if (col_ == 0) {                           // hết 1 lượt quét: tự co giãn biên độ
      prevY_ = -1;
      if (sMax_ > sMin_) {
        float span = sMax_ - sMin_;
        if (span < 200) { float c = (sMax_ + sMin_) / 2; sMin_ = c - 100; sMax_ = c + 100; span = 200; }
        lo_ = sMin_ - 0.1f * span; hi_ = sMax_ + 0.1f * span;
      }
      sMin_ = 1e9f; sMax_ = -1e9f;
    }
  }

  // Đánh dấu đỉnh R: lag = số mẫu tính từ đỉnh đến mẫu mới nhất
  void markBeat(int lag) {
    int c = col_ - (lag + (SPC - inCol_)) / SPC;
    c = (c % W + W) % W;
    tft_.fillCircle(c, WAVE_Y + 6, 3, TFT_RED);
  }

  void showStatus(const char* text, uint16_t bg, uint16_t fg) {
    if (text == lastStatus_ && bg == lastBg_) return;
    lastStatus_ = text; lastBg_ = bg;
    tft_.fillRect(150, 0, W - 150, 26, bg);
    tft_.setTextColor(fg, bg);
    tft_.setTextDatum(MC_DATUM);
    tft_.drawString(text, 150 + (W - 150) / 2, 13, 2);
  }

  void showNet(const char* text, uint16_t color) {     // trạng thái mạng, góc trái trên
    tft_.setTextDatum(ML_DATUM);
    tft_.setTextColor(color, TFT_BLACK);
    tft_.setTextPadding(100);
    tft_.drawString(text, 42, 13, 2);
    tft_.setTextPadding(0);
  }

  void showMetrics(bool valid, float bpm, float rr, float sdnn, float rmssd, bool hrv) {
    char b[24];
    tft_.setTextDatum(TL_DATUM);
    tft_.setTextColor(TFT_GREEN, TFT_BLACK);
    tft_.setTextPadding(104);
    if (valid) snprintf(b, sizeof b, "%d", (int)(bpm + 0.5f)); else strcpy(b, "--");
    tft_.drawString(b, 6, INFO_Y + 2, 7);
    tft_.setTextPadding(0);

    tft_.setTextColor(TFT_WHITE, TFT_BLACK);
    tft_.setTextPadding(150);
    line(b, sizeof b, "R-R", valid, rr, "ms");    tft_.drawString(b, 165, INFO_Y + 2, 2);
    line(b, sizeof b, "SDNN", hrv, sdnn, "ms");   tft_.drawString(b, 165, INFO_Y + 18, 2);
    line(b, sizeof b, "RMSSD", hrv, rmssd, "ms"); tft_.drawString(b, 165, INFO_Y + 34, 2);
    tft_.setTextPadding(0);
  }

 private:
  static void line(char* b, size_t n, const char* name, bool ok, float v, const char* unit) {
    if (ok) snprintf(b, n, "%-6s %4d %s", name, (int)(v + 0.5f), unit);
    else    snprintf(b, n, "%-6s   -- %s", name, unit);
  }

  int toY(float v) const {
    int y = WAVE_Y + WAVE_H - 1 - (int)((v - lo_) * (WAVE_H - 1) / (hi_ - lo_));
    if (y < WAVE_Y) y = WAVE_Y;
    if (y > WAVE_Y + WAVE_H - 1) y = WAVE_Y + WAVE_H - 1;
    return y;
  }

  void clearColumn(int x) {                    // xóa 1 cột và vẽ lại lưới
    tft_.drawFastVLine(x, WAVE_Y, WAVE_H, bgWave_);
    if (x % GRID == 0) {
      for (int y = WAVE_Y; y < WAVE_Y + WAVE_H; y += 3) tft_.drawPixel(x, y, grid_);
    } else {
      for (int y = WAVE_Y + GRID; y < WAVE_Y + WAVE_H; y += GRID) if (x % 3 == 0) tft_.drawPixel(x, y, grid_);
    }
  }

  TFT_eSPI tft_;
  uint16_t bgWave_ = 0, grid_ = 0;
  int col_ = 0, inCol_ = 0, prevY_ = -1;
  float cMin_ = 1e9f, cMax_ = -1e9f, cLast_ = 0; bool cHas_ = false;
  float sMin_ = 1e9f, sMax_ = -1e9f;
  float lo_ = -300, hi_ = 900;                  // biên độ ban đầu, tự chỉnh sau lượt quét đầu
  const char* lastStatus_ = nullptr; uint16_t lastBg_ = 0;
};
