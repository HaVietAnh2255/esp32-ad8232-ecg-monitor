// Bộ lọc cho SÓNG HIỂN THỊ: thông cao 0,5 Hz -> chặn 50 Hz -> thông thấp 40 Hz.
// Biquad theo công thức RBJ, Butterworth bậc 2 (Q = 0,707).
// Bộ phát hiện nhịp vẫn dùng tín hiệu thô như bản desktop (đã kiểm chứng).
#pragma once
#include <math.h>

struct Biquad {
  float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
  float process(float x) {
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
  void reset() { z1 = z2 = 0; }

  enum Type { LP, HP, NOTCH };
  static Biquad make(Type t, float fs, float f0, float q) {
    const float w = 2.0f * (float)M_PI * f0 / fs, c = cosf(w), al = sinf(w) / (2 * q);
    float b0, b1, b2;
    if (t == LP)      { b0 = (1 - c) / 2; b1 = 1 - c;     b2 = (1 - c) / 2; }
    else if (t == HP) { b0 = (1 + c) / 2; b1 = -(1 + c);  b2 = (1 + c) / 2; }
    else              { b0 = 1;           b1 = -2 * c;    b2 = 1; }
    const float a0 = 1 + al;
    Biquad f;
    f.b0 = b0 / a0; f.b1 = b1 / a0; f.b2 = b2 / a0;
    f.a1 = -2 * c / a0; f.a2 = (1 - al) / a0;
    return f;
  }
};

class EcgFilter {
 public:
  explicit EcgFilter(float fs = 250) {
    hp_ = Biquad::make(Biquad::HP, fs, 0.5f, 0.7071f);
    notch_ = Biquad::make(Biquad::NOTCH, fs, 50.0f, 10.0f);
    lp_ = Biquad::make(Biquad::LP, fs, 40.0f, 0.7071f);
  }
  void reset() { hp_.reset(); notch_.reset(); lp_.reset(); started_ = false; }
  float process(float x) {
    if (!started_) { x0_ = x; started_ = true; }   // trừ mức DC ban đầu -> không bị giật khi khởi động
    return lp_.process(notch_.process(hp_.process(x - x0_)));
  }
 private:
  Biquad hp_, notch_, lp_;
  float x0_ = 0;
  bool started_ = false;
};
