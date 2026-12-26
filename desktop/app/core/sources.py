"""Nguồn dữ liệu: cổng Serial (ESP32) hoặc Demo (giả lập). Cả hai đẩy Sample vào queue."""
import math
import queue
import threading
import time
from dataclasses import dataclass

import numpy as np
import serial

from app.config import BAUD, FS


@dataclass(slots=True)
class Sample:
    idx: int
    raw: int
    mv: float
    leadoff: int


@dataclass(slots=True)
class SourceError:
    message: str


def parse_line(line: bytes):
    """'idx,raw,mv,lo' -> Sample, hoặc None nếu dòng lỗi / log khởi động."""
    try:
        idx, raw, mv, lo = line.decode("ascii", errors="ignore").strip().split(",")
        return Sample(int(idx), int(raw), float(mv), int(lo))
    except ValueError:
        return None


class SerialSource(threading.Thread):
    def __init__(self, port: str, out_q: queue.Queue, baud: int = BAUD):
        super().__init__(daemon=True)
        self.port, self.baud, self.out_q = port, baud, out_q
        self._halt = threading.Event()

    def stop(self):
        self._halt.set()

    def run(self):
        try:
            with serial.Serial(self.port, self.baud, timeout=1) as ser:
                ser.reset_input_buffer()
                while not self._halt.is_set():
                    s = parse_line(ser.readline())
                    if s:
                        self.out_q.put(s)
        except serial.SerialException as e:
            self.out_q.put(SourceError(str(e)))


class DemoSource(threading.Thread):
    """ECG giả 72 BPM, chạy đúng nhịp thời gian thực."""
    def __init__(self, out_q: queue.Queue, bpm: float = 72):
        super().__init__(daemon=True)
        self.out_q, self.bpm = out_q, bpm
        self._halt = threading.Event()

    def stop(self):
        self._halt.set()

    @staticmethod
    def _beat(ph: float) -> float:
        g = lambda c, w, a: a * math.exp(-((ph - c) ** 2) / (2 * w * w))
        return (g(0.18, 0.025, 80) + g(0.37, 0.008, -60) + g(0.40, 0.010, 700)
                + g(0.43, 0.010, -150) + g(0.68, 0.045, 160))

    def run(self):
        rng = np.random.default_rng()
        t0, n, ph = time.perf_counter(), 0, 0.0
        while not self._halt.is_set():
            target = int((time.perf_counter() - t0) * FS)
            while n < target:
                ph = (ph + self.bpm / 60.0 / FS) % 1.0
                mv = 1500 + self._beat(ph) + rng.normal(0, 8) \
                     + 40 * math.sin(2 * math.pi * 0.2 * n / FS)
                self.out_q.put(Sample(n, int(mv / 3300 * 4095), mv, 0))
                n += 1
            time.sleep(0.004)
