"""Đồ thị ECG kiểu sweep: nét vẽ chạy trái->phải, hết khung quay lại đầu,
phía trước đầu vẽ luôn có một khoảng trống (NaN) ngăn tín hiệu cũ và mới.
Có chấm đỏ đánh dấu các đỉnh R đã được bộ phát hiện nhận ra."""
import numpy as np
import pyqtgraph as pg

from app.config import FS, GAP_SEC, WINDOW_SEC

N = FS * WINDOW_SEC
GAP = int(GAP_SEC * FS)


class SweepPlot:
    def __init__(self):
        pg.setConfigOptions(antialias=False)
        self.widget = pg.PlotWidget()
        self.widget.setBackground("k")
        self.widget.showGrid(x=True, y=True, alpha=0.25)
        self.widget.setLabel("bottom", "Thời gian (s)")
        self.widget.setLabel("left", "Điện áp tại chân ADC (mV)")
        for ax in ("bottom", "left"):
            self.widget.getAxis(ax).enableAutoSIPrefix(False)   # tránh "kmV"
        self.widget.setXRange(0, WINDOW_SEC, padding=0)
        self.widget.setMouseEnabled(False, False)
        self.widget.hideButtons()
        self._curve = self.widget.plot(pen=pg.mkPen("#00ff66", width=2), connect="finite")
        self._scatter = pg.ScatterPlotItem(size=9, pen=None, brush=pg.mkBrush("#ff3355"))
        self.widget.addItem(self._scatter)

        self._x = np.arange(N) / FS
        self._buf = np.full(N, np.nan)
        self._gap_off = np.arange(1, GAP + 1)
        self._markers: set[int] = set()
        self._head = 0
        self._frames = 0

    def reset(self):
        self._buf[:] = np.nan
        self._markers.clear()
        self._head = 0
        self._curve.setData(self._x, self._buf)
        self._scatter.setData([], [])

    def push_sample(self, v: float):
        self._buf[self._head] = v
        self._buf[(self._head + self._gap_off) % N] = np.nan
        self._markers.discard((self._head + GAP) % N)   # vị trí vừa bị xóa vào vùng trống
        self._head = (self._head + 1) % N

    def mark_beat(self, lookback: int):
        """Đánh dấu đỉnh cao nhất trong `lookback` mẫu gần nhất (đỉnh R)."""
        idx = (self._head - 1 - np.arange(lookback)) % N
        vals = self._buf[idx]
        if np.all(np.isnan(vals)):
            return
        self._markers.add(int(idx[np.nanargmax(vals)]))

    def redraw(self):
        self._curve.setData(self._x, self._buf)
        if self._markers:
            idx = np.fromiter(self._markers, dtype=int)
            ys = self._buf[idx]
            ok = ~np.isnan(ys)
            self._scatter.setData(self._x[idx][ok], ys[ok])
        else:
            self._scatter.setData([], [])
        self._frames += 1
        if self._frames % 15 == 0:
            self._autoscale()

    def _autoscale(self):
        v = self._buf[~np.isnan(self._buf)]
        if v.size < FS:
            return
        lo, hi = np.percentile(v, [0.5, 99.5])
        span = max(hi - lo, 20.0)
        self.widget.setYRange(lo - 0.15 * span, hi + 0.15 * span, padding=0)