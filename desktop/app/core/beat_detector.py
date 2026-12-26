"""Phát hiện đỉnh R kiểu Pan-Tompkins rút gọn, chạy streaming từng mẫu (không cần scipy).

Chuỗi xử lý:  làm mượt 5 mẫu -> đạo hàm 5 điểm -> bình phương -> tích phân cửa sổ 150 ms
              -> tìm đỉnh cục bộ -> ngưỡng thích nghi (SPKI/NPKI) + thời gian trơ 280 ms.
Đạo hàm đóng vai trò lọc cao thông nên trôi đường nền không ảnh hưởng.

Hai điểm bổ sung so với bản gốc:
  * Thời điểm nhịp (để tính R-R) KHÔNG lấy ở đỉnh tín hiệu tích phân (đỉnh rộng, lệch theo nhiễu)
    mà lấy ở điểm dốc lên mạnh nhất của đạo hàm trong 250 ms trước đó -> chính xác hơn nhiều.
  * Cổng biên độ: biên độ đỉnh-đỉnh trong 300 ms phải >= MIN_RANGE_MV, để nhiễu phẳng
    không bị đếm thành nhịp.
Chỉ dùng để ĐẾM NHỊP, không thay đổi sóng hiển thị / ghi CSV.
"""
from collections import deque

import numpy as np

from app.config import FS

MIN_RANGE_MV = 150.0   # QRS tại ADC của AD8232 thường vài trăm mV đến vài V


class BeatDetector:
    SMOOTH = 5

    def __init__(self, fs: int = FS, min_range_mv: float = MIN_RANGE_MV):
        self.fs = fs
        self.min_range = min_range_mv
        self.win = int(0.150 * fs)
        self.refractory = int(0.28 * fs)     # ~214 BPM tối đa
        self.learn_len = 2 * fs              # 2 s đầu để học biên độ
        self.rr = deque(maxlen=30)           # RR hợp lệ gần nhất (giây)
        self.reset()

    def reset(self):
        self.n = 0
        self._sm = deque(maxlen=self.SMOOTH)
        self._x = deque(maxlen=5)
        self._xs = deque(maxlen=int(0.30 * self.fs))     # tín hiệu đã mượt, cho cổng biên độ
        self._der = deque(maxlen=int(0.25 * self.fs))    # đạo hàm có dấu, để định vị nhịp
        self._sq = deque([0.0] * self.win, maxlen=self.win)
        self._sum = 0.0
        self._y1 = self._y2 = 0.0
        self._max_learn = 0.0
        self.spki = self.npki = self.thr = 0.0
        self.learned = False
        self.last_peak = None      # vị trí đỉnh tích phân (cho thời gian trơ / phát hiện treo)
        self.last_r = None         # vị trí sườn dốc nhất (cho R-R)
        self.rr.clear()
        self.rejected = 0
        self._reject_run = 0
        self.total_beats = 0

    def _upd_thr(self):
        self.thr = self.npki + 0.25 * (self.spki - self.npki)

    def _range_ok(self) -> bool:
        return (max(self._xs) - min(self._xs)) >= self.min_range

    def feed(self, x: float) -> bool:
        """Nạp 1 mẫu (mV). Trả True nếu vừa phát hiện một nhịp."""
        self.n += 1
        self._sm.append(x)
        xsm = sum(self._sm) / len(self._sm)
        self._x.append(xsm)
        self._xs.append(xsm)
        if len(self._x) < 5:
            return False
        a, b, _, d, e = self._x
        der = (2 * e + d - b - 2 * a) / 8.0
        self._der.append(der)
        sq = der * der
        self._sum += sq - self._sq[0]
        self._sq.append(sq)
        y = max(self._sum, 0.0) / self.win

        if not self.learned:
            self._max_learn = max(self._max_learn, y)
            if self.n >= self.learn_len:
                m = self._max_learn
                self.spki, self.npki = 0.6 * m, 0.05 * m
                self._upd_thr()
                self.learned = True
            self._y2, self._y1 = self._y1, y
            return False

        beat = False
        if self._y1 > self._y2 and self._y1 >= y and self._y1 > 0:   # đỉnh cục bộ tại n-1
            p, pos = self._y1, self.n - 1
            if p > self.thr and self._range_ok():
                if self.last_peak is None or pos - self.last_peak > self.refractory:
                    beat = True
                    self._on_beat(pos, p)
            else:
                self.npki = 0.125 * p + 0.875 * self.npki
                self._upd_thr()

        # lâu không thấy nhịp -> hạ dần ngưỡng
        ref = self.last_peak if self.last_peak is not None else self.learn_len
        if self.n - ref > 2 * self.fs and self.n % self.fs == 0:
            self.spki *= 0.8
            self._upd_thr()

        self._y2, self._y1 = self._y1, y
        return beat

    def _on_beat(self, pos: int, p: float):
        self.spki = 0.125 * p + 0.875 * self.spki
        self._upd_thr()
        arr = np.fromiter(self._der, dtype=float)
        k = int(arr.argmax())                          # sườn lên dốc nhất
        r_pos = self.n - (len(arr) - 1 - k)
        if self.last_r is not None:
            self._accept((r_pos - self.last_r) / self.fs)
        self.last_r = r_pos
        self.last_peak = pos
        self.total_beats += 1

    def _accept(self, rr: float):
        if not 0.3 <= rr <= 2.0:                       # 30..200 BPM
            self.rejected += 1
            return
        if len(self.rr) >= 5:
            med = float(np.median(list(self.rr)[-8:]))
            if abs(rr - med) > 0.3 * med:              # nhảy >30% so với trung vị -> nghi nhiễu
                self.rejected += 1
                self._reject_run += 1
                if self._reject_run >= 5:              # lệch liên tục -> nhịp thực sự đổi, học lại
                    self.rr.clear()
                    self._reject_run = 0
                return
        self._reject_run = 0
        self.rr.append(rr)

    def stalled(self) -> bool:
        return self.last_peak is None or self.n - self.last_peak > 3 * self.fs

    def metrics(self):
        if len(self.rr) < 3:
            return None
        rr = np.array(self.rr)
        out = dict(bpm=60.0 / rr[-8:].mean(), rr_ms=rr[-1] * 1000, sdnn=None, rmssd=None,
                   beats=self.total_beats, rejected=self.rejected)
        if len(rr) >= 8:
            out["sdnn"] = rr.std(ddof=1) * 1000
            out["rmssd"] = float(np.sqrt(np.mean(np.diff(rr) ** 2))) * 1000
        return out