import os
import queue
import sys
import time

import serial.tools.list_ports
from PyQt6 import QtCore, QtWidgets

from app.config import DATA_DIR, FS, UI_FPS
from app.core.beat_detector import BeatDetector
from app.core.recorder import CsvRecorder
from app.core.sources import DemoSource, SerialSource, SourceError
from app.ui.sweep_plot import SweepPlot

BEAT_LOOKBACK = int(0.22 * FS)     # tìm đỉnh R trong 220 ms trước thời điểm phát hiện


class MainWindow(QtWidgets.QMainWindow):
    def __init__(self):
        super().__init__()
        self.setWindowTitle("ECG Monitor - Hiển thị + Ghi CSV + Nhịp tim")
        self.resize(1100, 680)

        self.q: queue.Queue = queue.Queue()
        self.source = None
        self.recorder = CsvRecorder()
        self.plot = SweepPlot()
        self.detector = BeatDetector()

        self._last_idx = None
        self._lost = 0
        self._leadoff = 0
        self._was_off = False
        self._sat_n = 0
        self._sat_last = 0
        self._last_rx = 0.0
        self._rate, self._rate_n, self._rate_t0 = 0.0, 0, time.perf_counter()

        # ---- UI ----
        root = QtWidgets.QWidget()
        self.setCentralWidget(root)
        lay = QtWidgets.QVBoxLayout(root)
        bar = QtWidgets.QHBoxLayout()
        lay.addLayout(bar)

        self.cb_port = QtWidgets.QComboBox()
        self.cb_port.setMinimumWidth(260)
        btn_refresh = QtWidgets.QPushButton("Làm mới")
        btn_refresh.clicked.connect(self.refresh_ports)
        self.btn_conn = QtWidgets.QPushButton("Kết nối")
        self.btn_conn.clicked.connect(self.toggle_serial)
        self.btn_demo = QtWidgets.QPushButton("Demo")
        self.btn_demo.clicked.connect(self.toggle_demo)
        self.spin_demo = QtWidgets.QSpinBox()
        self.spin_demo.setRange(40, 200)
        self.spin_demo.setValue(72)
        self.spin_demo.setPrefix("Demo BPM: ")
        self.spin_demo.valueChanged.connect(self.demo_bpm_changed)
        self.btn_rec = QtWidgets.QPushButton("● Ghi CSV")
        self.btn_rec.setEnabled(False)
        self.btn_rec.clicked.connect(self.toggle_record)
        btn_folder = QtWidgets.QPushButton("Mở thư mục dữ liệu")
        btn_folder.clicked.connect(self.open_folder)

        for w in (self.cb_port, btn_refresh, self.btn_conn, self.btn_demo,
                  self.spin_demo, self.btn_rec, btn_folder):
            bar.addWidget(w)
        bar.addStretch()

        # thẻ chỉ số
        cards = QtWidgets.QHBoxLayout()
        lay.addLayout(cards)
        self.val = {}
        specs = [
            ("bpm", "NHỊP TIM (BPM)", "Trung bình 8 nhịp gần nhất"),
            ("rr", "KHOẢNG R-R (ms)", "Khoảng cách giữa hai đỉnh R gần nhất"),
            ("sdnn", "SDNN (ms)", "Độ lệch chuẩn của R-R trong 30 nhịp gần nhất (cần ≥ 8 nhịp). "
                                  "Độ phân giải ở 250 Hz là ±4 ms nên giá trị < ~5 ms không đáng tin."),
            ("rmssd", "RMSSD (ms)", "Biến thiên giữa các nhịp liên tiếp (cần ≥ 8 nhịp)"),
            ("cnt", "SỐ NHỊP / LOẠI BỎ", "Số nhịp phát hiện / số khoảng R-R bị loại vì nghi nhiễu"),
        ]
        for key, title, tip in specs:
            frame, lbl = self._make_card(title, tip)
            cards.addWidget(frame)
            self.val[key] = lbl

        lay.addWidget(self.plot.widget, 1)
        self.lbl = QtWidgets.QLabel("Chưa kết nối")
        self.statusBar().addWidget(self.lbl)

        self.refresh_ports()
        self.timer = QtCore.QTimer(self)
        self.timer.timeout.connect(self.tick)
        self.timer.start(int(1000 / UI_FPS))

    @staticmethod
    def _make_card(title, tip):
        frame = QtWidgets.QFrame()
        frame.setStyleSheet("QFrame{background:#1b1f27;border-radius:8px;}"
                            "QLabel{background:transparent;}")
        v = QtWidgets.QVBoxLayout(frame)
        v.setContentsMargins(12, 6, 12, 6)
        v.setSpacing(0)
        t = QtWidgets.QLabel(title)
        t.setStyleSheet("color:#9aa4b2;font-size:11px;")
        val = QtWidgets.QLabel("--")
        val.setStyleSheet("color:#00ff66;font-size:26px;font-weight:bold;")
        v.addWidget(t)
        v.addWidget(val)
        frame.setToolTip(tip)
        return frame, val

    def _clear_cards(self):
        for lbl in self.val.values():
            lbl.setText("--")

    def _update_cards(self):
        m = self.detector.metrics()
        if m is None:
            return
        self.val["bpm"].setText(f"{m['bpm']:.0f}")
        self.val["rr"].setText(f"{m['rr_ms']:.0f}")
        self.val["sdnn"].setText("--" if m["sdnn"] is None else f"{m['sdnn']:.0f}")
        self.val["rmssd"].setText("--" if m["rmssd"] is None else f"{m['rmssd']:.0f}")
        self.val["cnt"].setText(f"{m['beats']} / {m['rejected']}")

    # ---- điều khiển ----
    def refresh_ports(self):
        self.cb_port.clear()
        for p in serial.tools.list_ports.comports():
            self.cb_port.addItem(f"{p.device} - {p.description}", p.device)

    def _start_source(self, src, conn_text, demo_text):
        while not self.q.empty():
            self.q.get_nowait()
        self.plot.reset()
        self.detector.reset()
        self._clear_cards()
        self._last_idx, self._lost, self._leadoff, self._was_off = None, 0, 0, False
        self._sat_n = self._sat_last = 0
        self._last_rx = time.perf_counter()
        self.source = src
        src.start()
        self.btn_conn.setText(conn_text)
        self.btn_demo.setText(demo_text)
        self.btn_rec.setEnabled(True)

    def stop_source(self):
        self.stop_record()
        if self.source:
            self.source.stop()
            self.source = None
        self.btn_conn.setText("Kết nối")
        self.btn_demo.setText("Demo")
        self.btn_rec.setEnabled(False)

    def toggle_serial(self):
        if self.source:
            self.stop_source()
            self.lbl.setText("Đã ngắt")
            return
        port = self.cb_port.currentData()
        if not port:
            self.lbl.setText("Không thấy cổng COM nào")
            return
        self._start_source(SerialSource(port, self.q), "Ngắt", "Demo")

    def toggle_demo(self):
        if self.source:
            self.stop_source()
            self.lbl.setText("Đã dừng")
            return
        self._start_source(DemoSource(self.q, self.spin_demo.value()), "Kết nối", "Dừng demo")

    def demo_bpm_changed(self, v):
        if isinstance(self.source, DemoSource):
            self.source.bpm = v

    def toggle_record(self):
        if self.recorder.active:
            self.stop_record()
        else:
            self.recorder.start()
            self.btn_rec.setText("■ Dừng ghi")

    def stop_record(self):
        if self.recorder.active:
            self.recorder.stop()
        self.btn_rec.setText("● Ghi CSV")

    def open_folder(self):
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        if hasattr(os, "startfile"):
            os.startfile(DATA_DIR)  # Windows

    # ---- vòng cập nhật ----
    def tick(self):
        got = []
        while True:
            try:
                item = self.q.get_nowait()
            except queue.Empty:
                break
            if isinstance(item, SourceError):
                self.stop_source()
                self.lbl.setText(f"Lỗi cổng: {item.message}")
                return
            got.append(item)

        now = time.perf_counter()
        if got:
            self._last_rx = now
            for s in got:
                if self._last_idx is not None and s.idx > self._last_idx + 1:
                    self._lost += s.idx - self._last_idx - 1
                self._last_idx = s.idx
                self._leadoff = s.leadoff
                if s.raw >= 4090:
                    self._sat_n += 1
                self.recorder.write(s)
                self.plot.push_sample(s.mv)

                if s.leadoff:
                    if not self._was_off:          # vừa bong điện cực -> bỏ số liệu cũ
                        self.detector.reset()
                        self._clear_cards()
                elif self.detector.feed(s.mv):
                    self.plot.mark_beat(BEAT_LOOKBACK)
                    self._update_cards()
                self._was_off = bool(s.leadoff)
            self.plot.redraw()
            self._rate_n += len(got)

        if now - self._rate_t0 >= 1.0:
            self._rate = self._rate_n / (now - self._rate_t0)
            self._rate_n, self._rate_t0 = 0, now
            self._sat_last, self._sat_n = self._sat_n, 0
            if self.source and self.detector.stalled():
                self._clear_cards()
            self._update_label(now)

    def _update_label(self, now):
        if not self.source:
            return
        if now - self._last_rx > 2.0:
            self.lbl.setText("Đã kết nối nhưng KHÔNG nhận được dữ liệu "
                             "(kiểm tra cổng, baud, firmware)")
            return
        parts = [f"{self._rate:.0f} Hz (mục tiêu {FS})",
                 f"mất mẫu: {self._lost}",
                 "ĐIỆN CỰC BONG!" if self._leadoff else "điện cực OK"]
        if self._sat_last:
            parts.append(f"BÃO HÒA ADC ({self._sat_last} mẫu/s)")
        if not self.detector.learned and not self._leadoff:
            parts.append("đang học biên độ...")
        if self.recorder.active:
            parts.append(f"REC {self.recorder.path.name} ({self.recorder.rows} dòng)")
        self.lbl.setText("  |  ".join(parts))

    def closeEvent(self, e):
        self.stop_source()
        e.accept()


def run():
    app = QtWidgets.QApplication(sys.argv)
    w = MainWindow()
    w.show()
    sys.exit(app.exec())