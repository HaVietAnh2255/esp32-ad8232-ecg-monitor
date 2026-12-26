"""Ghi CSV theo phiên đo. Mỗi phiên = 1 file trong data/sessions/."""
import csv
import time
from datetime import datetime
from pathlib import Path

from app.config import DATA_DIR, FS
from app.core.sources import Sample

HEADER = ["sample_idx", "time_s", "pc_time", "adc_raw", "voltage_mv", "leadoff"]


class CsvRecorder:
    def __init__(self):
        self._f = None
        self._w = None
        self._first_idx = None
        self._last_flush = 0.0
        self.rows = 0
        self.path: Path | None = None

    @property
    def active(self) -> bool:
        return self._f is not None

    def start(self) -> Path:
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        self.path = DATA_DIR / datetime.now().strftime("ecg_%Y%m%d_%H%M%S.csv")
        self._f = open(self.path, "w", newline="", encoding="utf-8")
        self._w = csv.writer(self._f)
        self._w.writerow(HEADER)
        self._first_idx, self.rows = None, 0
        self._last_flush = time.monotonic()
        return self.path

    def write(self, s: Sample):
        if not self._f:
            return
        if self._first_idx is None:
            self._first_idx = s.idx
        self._w.writerow([
            s.idx,
            f"{(s.idx - self._first_idx) / FS:.3f}",
            datetime.now().isoformat(timespec="milliseconds"),
            s.raw,
            f"{s.mv:.1f}",
            s.leadoff,
        ])
        self.rows += 1
        if time.monotonic() - self._last_flush > 1.0:
            self._f.flush()
            self._last_flush = time.monotonic()

    def stop(self):
        if self._f:
            self._f.flush()
            self._f.close()
        self._f = self._w = None
