// ===== WiFi + MQTT (TLS) chạy trên NHÂN 0 =====
// Nhân 1 chỉ việc bỏ bản tin vào hàng đợi txQ; nếu mất mạng thì bản tin bị bỏ,
// việc đo, màn hình, LED trên thiết bị KHÔNG bị ảnh hưởng.
#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <Preferences.h>
#include <time.h>
#include "secrets.h"
#include "config.h"

#define TOPIC_BASE "ecg/dev1/"

struct TxMsg { char topic[24]; char payload[320]; bool retain; };

enum NetState { NET_WIFI, NET_MQTT, NET_OK };
static volatile NetState netState = NET_WIFI;

// cài đặt dùng chung giữa 2 nhân
static volatile int  hrLow = DEFAULT_HR_LOW, hrHigh = DEFAULT_HR_HIGH;
static volatile bool alertsOn = true;
static volatile bool ackRequest = false;
static volatile bool settingsChanged = false;   // báo cho nhân 1 biết vừa đổi ngưỡng

// 2 hàng đợi: txQ cho sóng (mất vài gói không sao),
// prioQ cho cảnh báo / chỉ số / cài đặt (gửi trước, không bị sóng chen mất chỗ)
static QueueHandle_t txQ, prioQ;
static WiFiClientSecure tlsClient;
static PubSubClient mqtt(tlsClient);

// Bỏ 1 bản tin vào hàng đợi gửi (gọi từ nhân 1).
// Sóng: đầy thì bỏ. Còn lại (alert, vitals, settings): vào hàng ưu tiên.
static void enqueue(const char* sub, const char* payload, bool retain = false) {
  TxMsg m;
  snprintf(m.topic, sizeof m.topic, TOPIC_BASE "%s", sub);
  strlcpy(m.payload, payload, sizeof m.payload);
  m.retain = retain;
  bool important = strcmp(sub, "wave") != 0;
  xQueueSend(important ? prioQ : txQ, &m, important ? pdMS_TO_TICKS(5) : 0);
}

static void dropAll() {
  TxMsg m;
  while (xQueueReceive(txQ, &m, 0) == pdTRUE) {}
  while (xQueueReceive(prioQ, &m, 0) == pdTRUE) {}
}

static void publishSettings() {
  char b[96];
  snprintf(b, sizeof b, "{\"hrLow\":%d,\"hrHigh\":%d,\"alerts\":%s}", hrLow, hrHigh, alertsOn ? "true" : "false");
  enqueue("settings", b, true);
}

static void saveSettings() {
  Preferences p;
  p.begin("ecg", false);
  p.putInt("hrLow", hrLow); p.putInt("hrHigh", hrHigh); p.putBool("alerts", alertsOn);
  p.end();
}

// Nhận lệnh từ Dashboard: {"hrLow":45} {"hrHigh":130} {"alerts":false} {"ack":true}
static void onMqtt(char* topic, byte* payload, unsigned int len) {
  JsonDocument doc;
  if (deserializeJson(doc, payload, len)) { Serial.println("# cmd: JSON loi"); return; }
  bool changed = false;
  if (doc["hrLow"].is<int>())  { int v = doc["hrLow"];  if (v >= 30 && v < hrHigh) { hrLow = v; changed = true; } }
  if (doc["hrHigh"].is<int>()) { int v = doc["hrHigh"]; if (v <= 220 && v > hrLow) { hrHigh = v; changed = true; } }
  if (doc["alerts"].is<bool>()) { alertsOn = doc["alerts"].as<bool>(); changed = true; }
  if (doc["ack"].is<bool>() || doc["buzzer"].is<const char*>()) ackRequest = true;
  if (changed) { saveSettings(); publishSettings(); settingsChanged = true; }
  Serial.printf("# cmd: nguong %d-%d, canh bao %s\n", hrLow, hrHigh, alertsOn ? "bat" : "tat");
}

static void netTask(void*) {
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);              // tắt tiết kiệm điện để gửi đều
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);

  tlsClient.setCACert(MQTT_CA);
  mqtt.setServer(MQTT_HOST, MQTT_PORT);
  mqtt.setBufferSize(1024);
  mqtt.setKeepAlive(10);              // mất điện -> broker báo offline sau ~15 s
  mqtt.setCallback(onMqtt);

  char clientId[32];
  snprintf(clientId, sizeof clientId, "ecg-dev1-%06lx", (unsigned long)(ESP.getEfuseMac() & 0xFFFFFF));
  bool timeOk = false;
  uint32_t lastTry = 0;
  TxMsg m;

  for (;;) {
    if (WiFi.status() != WL_CONNECTED) {
      netState = NET_WIFI;
      dropAll();                                           // bỏ dữ liệu cũ
      vTaskDelay(pdMS_TO_TICKS(500));
      continue;
    }
    if (!timeOk) {                                         // TLS cần giờ thật để kiểm tra chứng chỉ
      configTime(7 * 3600, 0, "pool.ntp.org", "time.google.com");
      struct tm t;
      timeOk = getLocalTime(&t, 5000);
      Serial.println(timeOk ? "# NTP ok" : "# NTP chua dong bo, thu lai");
      if (!timeOk) continue;
    }
    if (!mqtt.connected()) {
      netState = NET_MQTT;
      dropAll();
      if (millis() - lastTry > 3000) {
        lastTry = millis();
        Serial.println("# MQTT dang ket noi...");
        if (mqtt.connect(clientId, MQTT_USER, MQTT_PASS, TOPIC_BASE "status", 1, true, "offline")) {
          mqtt.subscribe(TOPIC_BASE "cmd");
          mqtt.publish(TOPIC_BASE "status", "online", true);
          publishSettings();
          Serial.println("# MQTT da ket noi");
        } else {
          Serial.printf("# MQTT loi, rc=%d\n", mqtt.state());
        }
      }
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    netState = NET_OK;
    mqtt.loop();
    while (xQueueReceive(prioQ, &m, 0) == pdTRUE) {          // ưu tiên gửi trước
      mqtt.publish(m.topic, m.payload, m.retain);
      mqtt.loop();
    }
    while (xQueueReceive(txQ, &m, pdMS_TO_TICKS(10)) == pdTRUE) {
      mqtt.publish(m.topic, m.payload, m.retain);
      mqtt.loop();
      if (uxQueueMessagesWaiting(prioQ)) break;                // có tin ưu tiên -> quay lại gửi ngay
    }
  }
}

static void netBegin() {
  txQ = xQueueCreate(40, sizeof(TxMsg));
  prioQ = xQueueCreate(10, sizeof(TxMsg));
  xTaskCreatePinnedToCore(netTask, "net", 8192, nullptr, 3, nullptr, 0);
}