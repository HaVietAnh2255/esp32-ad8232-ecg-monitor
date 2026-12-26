// Phát hiện đỉnh R kiểu Pan-Tompkins rút gọn, chạy từng mẫu.
// Chuyển nguyên logic từ desktop/app/core/beat_detector.py sang C++.
//   làm mượt 5 mẫu -> đạo hàm 5 điểm -> bình phương -> tích phân 150 ms
//   -> đỉnh cục bộ -> ngưỡng thích nghi SPKI/NPKI + thời gian trơ 280 ms
//   + cổng biên độ 300 ms + định vị R ở sườn dốc lên mạnh nhất.
#pragma once
#include <math.h>
#include <stdint.h>

template <int CAP>
struct Ring {                      // giống deque(maxlen=len), at(0) = cũ nhất
  float d[CAP];
  int len = CAP, head = 0, count = 0;
  void init(int l) { len = l; head = 0; count = 0; }
  void push(float v) { d[head] = v; head = (head + 1) % len; if (count < len) count++; }
  float at(int i) const { return d[(head - count + i + 2 * len) % len]; }
  void clear() { head = 0; count = 0; }
};

class BeatDetector {
 public:
  struct Metrics {
    bool valid = false, hrvValid = false;
    float bpm = 0, rrMs = 0, sdnn = 0, rmssd = 0, cv8 = 0;
    uint32_t beats = 0, rejected = 0;
  };

  explicit BeatDetector(int fs = 250, float minRangeMv = 150.0f) : fs_(fs), minRange_(minRangeMv) {
    win_ = (int)(0.150 * fs);
    refractory_ = (int)(0.28 * fs);
    learnLen_ = 2 * fs;
    reset();
  }

  void reset() {
    n_ = 0;
    sm_.init(5); x5_.init(5);
    xs_.init((int)(0.30 * fs_));
    der_.init((int)(0.25 * fs_));
    for (int i = 0; i < win_; i++) sq_[i] = 0;
    sqIdx_ = 0; sum_ = 0; y1_ = y2_ = 0; maxLearn_ = 0;
    spki_ = npki_ = thr_ = 0;
    learned_ = false;
    lastPeak_ = lastR_ = -1;
    rr_.init(30);
    rejected_ = 0; rejectRun_ = 0; totalBeats_ = 0; lastLag_ = 0;
  }

  // Nạp 1 mẫu (mV). Trả true nếu vừa phát hiện một nhịp.
  bool feed(float x) {
    n_++;
    sm_.push(x);
    float s = 0;
    for (int i = 0; i < sm_.count; i++) s += sm_.at(i);
    float xsm = s / sm_.count;
    x5_.push(xsm);
    xs_.push(xsm);
    if (x5_.count < 5) return false;

    float a = x5_.at(0), b = x5_.at(1), d = x5_.at(3), e = x5_.at(4);
    float der = (2 * e + d - b - 2 * a) / 8.0f;
    der_.push(der);
    double sq = (double)der * der;
    sum_ += sq - sq_[sqIdx_];
    sq_[sqIdx_] = sq;
    sqIdx_ = (sqIdx_ + 1) % win_;
    double y = (sum_ > 0 ? sum_ : 0) / win_;

    if (!learned_) {
      if (y > maxLearn_) maxLearn_ = y;
      if (n_ >= learnLen_) {
        spki_ = 0.6 * maxLearn_; npki_ = 0.05 * maxLearn_;
        updThr(); learned_ = true;
      }
      y2_ = y1_; y1_ = y;
      return false;
    }

    bool beat = false;
    if (y1_ > y2_ && y1_ >= y && y1_ > 0) {          // đỉnh cục bộ tại n-1
      double p = y1_;
      int32_t pos = n_ - 1;
      if (p > thr_ && rangeOk()) {
        if (lastPeak_ < 0 || pos - lastPeak_ > refractory_) { beat = true; onBeat(pos, p); }
      } else {
        npki_ = 0.125 * p + 0.875 * npki_; updThr();
      }
    }
    // lâu không thấy nhịp -> hạ dần ngưỡng
    int32_t ref = lastPeak_ >= 0 ? lastPeak_ : learnLen_;
    if (n_ - ref > 2 * fs_ && n_ % fs_ == 0) { spki_ *= 0.8; updThr(); }

    y2_ = y1_; y1_ = y;
    return beat;
  }

  bool learned() const { return learned_; }
  bool stalled() const { return lastPeak_ < 0 || n_ - lastPeak_ > 3 * fs_; }
  int rejectRun() const { return rejectRun_; }
  int lastLag() const { return lastLag_; }      // đỉnh R vừa tìm nằm cách mẫu mới nhất bao nhiêu mẫu

  Metrics metrics() const {
    Metrics m;
    int c = rr_.count;
    if (c < 3) return m;
    m.valid = true;
    int k = c < 8 ? c : 8;
    double mean8 = 0;
    for (int i = c - k; i < c; i++) mean8 += rr_.at(i);
    mean8 /= k;
    m.bpm = 60.0 / mean8;
    m.rrMs = rr_.at(c - 1) * 1000;
    m.beats = totalBeats_; m.rejected = rejected_;
    double v8 = 0;
    for (int i = c - k; i < c; i++) v8 += (rr_.at(i) - mean8) * (rr_.at(i) - mean8);
    m.cv8 = k > 1 ? sqrt(v8 / (k - 1)) / mean8 : 0;   // hệ số biến thiên 8 nhịp gần nhất
    if (c >= 8) {
      double mean = 0, var = 0, d2 = 0;
      for (int i = 0; i < c; i++) mean += rr_.at(i);
      mean /= c;
      for (int i = 0; i < c; i++) var += (rr_.at(i) - mean) * (rr_.at(i) - mean);
      for (int i = 1; i < c; i++) { double d = rr_.at(i) - rr_.at(i - 1); d2 += d * d; }
      m.sdnn = sqrt(var / (c - 1)) * 1000;
      m.rmssd = sqrt(d2 / (c - 1)) * 1000;
      m.hrvValid = true;
    }
    return m;
  }

 private:
  void updThr() { thr_ = npki_ + 0.25 * (spki_ - npki_); }

  bool rangeOk() const {
    float lo = xs_.at(0), hi = lo;
    for (int i = 1; i < xs_.count; i++) { float v = xs_.at(i); if (v < lo) lo = v; if (v > hi) hi = v; }
    return (hi - lo) >= minRange_;
  }

  void onBeat(int32_t pos, double p) {
    spki_ = 0.125 * p + 0.875 * spki_; updThr();
    int k = 0;
    for (int i = 1; i < der_.count; i++) if (der_.at(i) > der_.at(k)) k = i;   // sườn lên dốc nhất
    int32_t rPos = n_ - (der_.count - 1 - k);
    lastLag_ = n_ - rPos;
    if (lastR_ >= 0) accept((float)(rPos - lastR_) / fs_);
    lastR_ = rPos; lastPeak_ = pos; totalBeats_++;
  }

  void accept(float rr) {
    if (rr < 0.3f || rr > 2.0f) { rejected_++; return; }      // 30..200 BPM
    if (rr_.count >= 5) {
      float t[8]; int k = rr_.count < 8 ? rr_.count : 8;
      for (int i = 0; i < k; i++) t[i] = rr_.at(rr_.count - k + i);
      for (int i = 1; i < k; i++) { float v = t[i]; int j = i - 1; while (j >= 0 && t[j] > v) { t[j + 1] = t[j]; j--; } t[j + 1] = v; }
      float med = (k % 2) ? t[k / 2] : 0.5f * (t[k / 2 - 1] + t[k / 2]);
      if (fabsf(rr - med) > 0.3f * med) {                   // lệch >30% so với trung vị -> nghi nhiễu
        rejected_++;
        if (++rejectRun_ >= 5) { rr_.clear(); rejectRun_ = 0; }   // lệch liên tục -> học lại
        return;
      }
    }
    rejectRun_ = 0;
    rr_.push(rr);
  }

  int fs_, win_, refractory_, learnLen_;
  float minRange_;
  int32_t n_, lastPeak_, lastR_;
  Ring<8> sm_, x5_;
  Ring<128> xs_, der_;
  Ring<32> rr_;
  double sq_[64];
  int sqIdx_;
  double sum_, y1_, y2_, maxLearn_, spki_, npki_, thr_;
  bool learned_;
  uint32_t rejected_, totalBeats_;
  int rejectRun_, lastLag_;
};
