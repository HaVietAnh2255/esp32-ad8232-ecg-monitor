from pathlib import Path

FS = 250            # Hz - phải khớp firmware
BAUD = 115200       # phải khớp monitor_speed / Serial.begin

WINDOW_SEC = 6      # độ rộng màn hình sweep (giây)
GAP_SEC = 0.25      # khoảng trống giữa tín hiệu mới và cũ (giây)
UI_FPS = 30

# ecg_project/data/sessions
DATA_DIR = Path(__file__).resolve().parents[2] / "data" / "sessions"
