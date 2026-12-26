// ============================================================
//  ECG Monitor - BƯỚC C: đo + phát hiện nhịp + TFT + LED + nút + MQTT
//
//  Nhân 1, ưu tiên cao : samplerTask - lấy mẫu đúng 250 Hz, đẩy vào hàng đợi
//  Nhân 1, loop()      : lọc, phát hiện nhịp, vẽ TFT, cảnh báo, LED, nút,
//                        đóng gói bản tin MQTT
//  Nhân 0, netTask     : WiFi + MQTT TLS (net.h)
// ============================================================
#include <Arduino.h>
#include <Preferences.h>
#include "config.h"
#include "beat_detector.h"
#include "ecg_filter.h"
#include "display.h"
#include "net.h"

struct Sample { uint32_t idx; int16_t raw; int16_t mv; uint8_t lo; };

static QueueHandle_t sampleQ;
static volatile uint32_t dropped = 0;

static BeatDetector detector(FS);
static EcgFilter filter(FS);
static EcgDisplay screen;
static Preferences prefs;

// cài đặt hrLow, hrHigh, alertsOn nằm trong net.h (dùng chung 2 nhân)

// ---- gói sóng gửi MQTT: 25 mẫu = 100 ms ----
constexpr int BATCH = 25;
static int16_t batch[BATCH];
static int batchN = 0;
static uint32_t batchSeq = 0;
static bool batchLo = false;

// ---- trạng thái ----
enum State { ST_LEARNING, ST_WAIT, ST_NORMAL, ST_LEADOFF, ST_ALERT };
enum Alert { AL_NONE, AL_TACHY, AL_BRADY, AL_IRREG, AL_PAUSE };
static State state = ST_LEARNING;
static Alert alertNow = AL_NONE, candidate = AL_NONE;
static int candSec = 0, okSec = 0;
static bool acked = false;
static bool wasOff = true;
static uint32_t secCounter = 0, onSince = 0;
static uint32_t beatFlashUntil = 0;
static BeatDetector::Metrics met;

// ================= LẤY MẪU =================
static void samplerTask(void*) {
  uint32_t idx = 0;
  TickType_t last = xTaskGetTickCount();
  for (;;) {
    vTaskDelayUntil(&last, pdMS_TO_TICKS(1000 / FS));      // 4 ms
    uint32_t accRaw = 0, accMv = 0;
    for (int i = 0; i < OVERSAMPLE; i++) {
      accRaw += analogRead(ECG_PIN);
      accMv  += analogReadMilliVolts(ECG_PIN);
    }
    Sample s{ idx++, (int16_t)(accRaw / OVERSAMPLE), (int16_t)(accMv / OVERSAMPLE),
              (uint8_t)(digitalRead(LO_P_PIN) | digitalRead(LO_N_PIN)) };
    if (xQueueSend(sampleQ, &s, 0) != pdTRUE) dropped++;
  }
}

// ================= LED =================
static void led(bool r, bool g, bool b) {
  digitalWrite(LED_R_PIN, r); digitalWrite(LED_G_PIN, g); digitalWrite(LED_B_PIN, b);
}

static void updateLed() {
  uint32_t t = millis();
  bool blinkSlow = (t / 250) % 2, blinkFast = (t / 125) % 2;
  switch (state) {
    case ST_LEADOFF:  led(blinkSlow, blinkSlow, 0); break;              // vàng nhấp nháy
    case ST_LEARNING:
    case ST_WAIT:     led(0, 0, 1); break;                              // xanh dương
    case ST_ALERT:    led(acked ? 1 : blinkFast, 0, 0); break;          // đỏ (đã xác nhận: sáng đứng)
    case ST_NORMAL:   led(0, 1, 0); break;                              // xanh lá sáng đứng           // xanh lá chớp theo nhịp
  }
}

// ================= CẢNH BÁO (gọi mỗi giây) =================
static const char* alertText(Alert a) {
  switch (a) {
    case AL_TACHY: return "NHIP NHANH";
    case AL_BRADY: return "NHIP CHAM";
    case AL_IRREG: return "NHIP KHONG DEU?";
    case AL_PAUSE: return "KHONG THAY NHIP";
    default:       return "";
  }
}

static void evaluateInner(bool leadOff);

static const char* alertCode(Alert a) {
  switch (a) {
    case AL_TACHY: return "tachy";
    case AL_BRADY: return "brady";
    case AL_IRREG: return "irregular";
    case AL_PAUSE: return "pause";
    default:       return "clear";
  }
}

static const char* stateCode() {
  switch (state) {
    case ST_LEADOFF:  return "leadoff";
    case ST_LEARNING: return "learning";
    case ST_WAIT:     return "wait";
    case ST_ALERT:    return "alert";
    default:          return "normal";
  }
}

static void showNet() {
  static int last = -1;
  if (last == netState) return;
  last = netState;
  if (netState == NET_OK)        screen.showNet("MQTT OK", TFT_GREEN);
  else if (netState == NET_MQTT) screen.showNet("MQTT...", TFT_YELLOW);
  else                           screen.showNet("WIFI...", TFT_ORANGE);
}

static void sendVitals() {
  char b[200];
  bool ok = met.valid && !detector.stalled() && state != ST_LEADOFF;
  snprintf(b, sizeof b,
           "{\"bpm\":%d,\"rr\":%d,\"sdnn\":%d,\"rmssd\":%d,\"state\":\"%s\",\"alert\":\"%s\",\"acked\":%s}",
           ok ? (int)(met.bpm + 0.5f) : 0, ok ? (int)met.rrMs : 0,
           ok && met.hrvValid ? (int)met.sdnn : 0, ok && met.hrvValid ? (int)met.rmssd : 0,
           stateCode(), alertCode(alertNow), acked ? "true" : "false");
  enqueue("vitals", b);
}

static void sendAlertChange(Alert before) {
  if (alertNow == before || !alertsOn) return;
  char b[64];
  bool ok = met.valid && !detector.stalled();
  if (alertNow == AL_NONE) snprintf(b, sizeof b, "{\"type\":\"clear\"}");
  else snprintf(b, sizeof b, "{\"type\":\"%s\",\"bpm\":%d}", alertCode(alertNow), ok ? (int)(met.bpm + 0.5f) : 0);
  enqueue("alert", b);
}

static void evaluateEverySecond(bool leadOff) {
  Alert before = alertNow;
  evaluateInner(leadOff);
  sendAlertChange(before);
  sendVitals();
  showNet();
}

static void evaluateInner(bool leadOff) {
  met = detector.metrics();

  if (leadOff) {
    state = ST_LEADOFF; alertNow = AL_NONE; candidate = AL_NONE; candSec = okSec = 0;
    screen.showStatus("DIEN CUC ROI", TFT_YELLOW, TFT_BLACK);
    screen.showMetrics(false, 0, 0, 0, 0, false);
    return;
  }
  if (!detector.learned()) { state = ST_LEARNING; screen.showStatus("DANG HOC...", TFT_BLUE, TFT_WHITE); return; }

  // Ứng viên cảnh báo trong giây này
  Alert c = AL_NONE;
  bool pause = detector.stalled() && secCounter - onSince > 5;
  if (pause) c = AL_PAUSE;
  else if (met.valid) {
    if (met.bpm > hrHigh) c = AL_TACHY;
    else if (met.bpm < hrLow) c = AL_BRADY;
    else if ((met.hrvValid && met.cv8 > IRREG_CV) || detector.rejectRun() >= 3) c = AL_IRREG;
  }

  if (c != AL_NONE) {
    okSec = 0;
    candSec = (c == candidate) ? candSec + 1 : 1;
    candidate = c;
    if ((c == AL_PAUSE || candSec >= ALERT_HOLD_SEC) && alertNow != c) { alertNow = c; acked = false; }
  } else {
    candidate = AL_NONE; candSec = 0;
    if (alertNow != AL_NONE && ++okSec >= ALERT_CLEAR_SEC) alertNow = AL_NONE;
  }

  if (alertNow != AL_NONE && alertsOn) {
    state = ST_ALERT;
    screen.showStatus(alertText(alertNow), acked ? TFT_ORANGE : TFT_RED, TFT_WHITE);   // cam = đã xác nhận
  } else if (!met.valid || detector.stalled()) {
    state = ST_WAIT;
    screen.showStatus("CHO DU NHIP...", TFT_BLUE, TFT_WHITE);
  } else {
    state = ST_NORMAL;
    screen.showStatus(alertsOn ? "BINH THUONG" : "BT (TAT CANH BAO)", TFT_DARKGREEN, TFT_WHITE);
  }
  if (detector.stalled()) screen.showMetrics(false, 0, 0, 0, 0, false);
  else screen.showMetrics(met.valid, met.bpm, met.rrMs, met.sdnn, met.rmssd, met.hrvValid);
}

// ================= NÚT BẤM =================
// Nhấn ngắn: xác nhận cảnh báo (LED đỏ thôi nhấp nháy)
// Giữ 2 giây: học lại từ đầu (dùng sau khi dán lại điện cực)
static void handleButton() {
  static bool stable = HIGH, lastRead = HIGH, longDone = false;
  static uint32_t tChange = 0, tPress = 0;
  bool r = digitalRead(BTN_PIN);
  uint32_t t = millis();
  if (r != lastRead) { lastRead = r; tChange = t; }
  if (t - tChange < 30) return;                         // chống dội phím
  if (r != stable) {
    stable = r;
    if (stable == LOW) { tPress = t; longDone = false; }
    else if (!longDone && t - tPress < 1000) {
      if (state == ST_ALERT && !acked) {
        acked = true;
        enqueue("alert", "{\"type\":\"ack\",\"by\":\"device\"}");
      }
      Serial.println("# nut: xac nhan canh bao");
    }
  }
  if (stable == LOW && !longDone && t - tPress >= 2000) {
    longDone = true;
    detector.reset(); filter.reset();
    alertNow = AL_NONE; candidate = AL_NONE; candSec = okSec = 0;
    onSince = secCounter;
    Serial.println("# nut: hoc lai");
  }
}

// ================= XỬ LÝ 1 MẪU =================
static void processSample(const Sample& s) {
  bool off = s.lo;
#if SERIAL_STREAM
  Serial.printf("%lu,%d,%d,%d\n", (unsigned long)s.idx, s.raw, s.mv, s.lo);
#endif
  if (off && !wasOff) {                    // vừa bong điện cực -> bỏ số liệu cũ
    detector.reset();
    alertNow = AL_NONE;
    if (s.idx > FS) enqueue("alert", "{\"type\":\"leadoff\"}");
  }
  if (!off && wasOff) {                    // vừa dán lại -> khởi động lại bộ lọc
    filter.reset();
    onSince = secCounter;
  }
  wasOff = off;

  float y = off ? 0 : filter.process(s.mv);
  screen.pushSample(y, off);

  // gom 25 mẫu đã lọc thành 1 gói gửi MQTT
  batch[batchN++] = (int16_t)lroundf(y);
  batchLo |= off;
  if (batchN == BATCH) {
    if (netState == NET_OK) {
      char b[320];
      int p = snprintf(b, sizeof b, "{\"seq\":%lu,\"fs\":%lu,\"lo\":%d,\"data\":[",
                       (unsigned long)batchSeq, (unsigned long)FS, batchLo ? 1 : 0);
      for (int i = 0; i < BATCH && p < (int)sizeof b - 8; i++)
        p += snprintf(b + p, sizeof b - p, i ? ",%d" : "%d", batch[i]);
      snprintf(b + p, sizeof b - p, "]}");
      enqueue("wave", b);
    }
    batchSeq++; batchN = 0; batchLo = false;
  }

  if (!off && detector.feed(s.mv)) {
    screen.markBeat(detector.lastLag());
    beatFlashUntil = millis() + 80;
  }

  if (s.idx % FS == 0) { secCounter++; evaluateEverySecond(off); }
}

// ================= SETUP / LOOP =================
void setup() {
  Serial.begin(115200);
  pinMode(LO_P_PIN, INPUT);
  pinMode(LO_N_PIN, INPUT);
  pinMode(LED_R_PIN, OUTPUT); pinMode(LED_G_PIN, OUTPUT); pinMode(LED_B_PIN, OUTPUT);
  pinMode(BTN_PIN, INPUT_PULLUP);
  led(0, 0, 1);

  analogReadResolution(12);
  analogSetPinAttenuation(ECG_PIN, ADC_11db);   // ~0..3,1 V

  prefs.begin("ecg", true);
  hrLow = prefs.getInt("hrLow", DEFAULT_HR_LOW);
  hrHigh = prefs.getInt("hrHigh", DEFAULT_HR_HIGH);
  alertsOn = prefs.getBool("alerts", true);
  prefs.end();

  screen.begin();
  Serial.printf("# ECG start. nguong %d-%d, canh bao %s\n", (int)hrLow, (int)hrHigh, alertsOn ? "bat" : "tat");

  netBegin();                                    // WiFi + MQTT trên nhân 0
  sampleQ = xQueueCreate(256, sizeof(Sample));   // đệm ~1 s
  xTaskCreatePinnedToCore(samplerTask, "sampler", 4096, nullptr, 10, nullptr, 1);
}

void loop() {
  Sample s;
  int n = 0;
  while (xQueueReceive(sampleQ, &s, 0) == pdTRUE) { processSample(s); n++; }
  handleButton();
  if (ackRequest) {
    ackRequest = false;
    if (state == ST_ALERT && !acked) {
      acked = true;
      enqueue("alert", "{\"type\":\"ack\",\"by\":\"remote\"}");
    }
    Serial.println("# dashboard: xac nhan canh bao");
  }  updateLed();

  static uint32_t lastDrop = 0;
  if (dropped != lastDrop) { Serial.printf("# mat %lu mau (hang doi day)\n", (unsigned long)dropped); lastDrop = dropped; }
  if (n == 0) delay(1);
}
