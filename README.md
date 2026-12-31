# ECG Monitor: thiết bị đo và theo dõi điện tâm đồ thời gian thực qua IoT

IoT Apps Dev · ESP32-S3 · AD8232 · MQTT · Node-RED Dashboard · PlatformIO

* Sinh viên thực hiện: Hà Việt Anh – [23001575]
* Giảng viên hướng dẫn: Nguyễn Anh Tuấn

> *A low-cost single-lead ECG monitor: live waveform on a TFT screen, heart-rate & HRV, rhythm alerts, and remote monitoring via MQTT + Node-RED. Educational project – not a medical device.*

![Thiết bị hoàn chỉnh](images/device.jpg)

**Video demo:** https://youtu.be/sRDQMf83gFo

**Hackaday.io:** https://hackaday.io/project/208026-wireless-ecg-monitor-with-esp32-s3-ad8232

---

## 1. Đặt bài toán

Bệnh tim mạch là một trong những nguyên nhân gây tử vong hàng đầu, đặc biệt ở người cao tuổi. Nhiều rối loạn nhịp tim chỉ xuất hiện thoáng qua nên rất dễ bị bỏ sót khi đi khám định kỳ. Trong khi đó:

- Máy đo ECG trên thị trường **đắt và khó mua**, chủ yếu dành cho bệnh viện.
- Đồng hồ, vòng đeo thông minh phần lớn chỉ cho **một con số nhịp tim**, không hiển thị **dạng sóng**.
- Người thân ở xa **không có cách theo dõi** tình trạng tim của người già trong nhà.

Gia đình em có người cao tuổi, nên em muốn làm một thiết bị **giá rẻ**, đo và **hiển thị được dạng sóng ECG**, tự **cảnh báo khi bất thường**, và cho phép **theo dõi từ xa**.

## 2. Tính năng

| Nhóm | Chức năng |
|---|---|
| Đo | Lấy mẫu 250 Hz, trung bình 4 lần đọc ADC (có hiệu chuẩn eFuse), phát hiện điện cực rơi |
| Xử lý | Lọc 0,5–40 Hz + chặn 50 Hz cho sóng hiển thị; phát hiện đỉnh R bằng Pan-Tompkins rút gọn |
| Chỉ số | BPM, khoảng R-R, SDNN, RMSSD |
| Hiển thị tại chỗ | Màn TFT 2.4" nằm ngang: sóng kiểu sweep, chấm đỏ tại đỉnh R, chỉ số, trạng thái mạng |
| Cảnh báo | Nhịp nhanh, nhịp chậm, nhịp không đều (nghi ngờ), không thấy nhịp, điện cực rơi – qua LED RGB và màn hình |
| Nút bấm | Nhấn ngắn: xác nhận cảnh báo · Giữ 2 s: học lại biên độ |
| Từ xa | Dashboard: sóng trực tiếp, chỉ số, nhật ký cảnh báo, báo mất kết nối |
| Điều khiển từ xa | Chỉnh ngưỡng nhịp, bật/tắt cảnh báo, xác nhận cảnh báo – cài đặt lưu vào flash |
| Độc lập | Mất mạng vẫn đo, hiển thị và cảnh báo tại chỗ |

### Màu LED

| Màu | Ý nghĩa |
|---|---|
| Xanh dương | Đang học biên độ / chờ đủ nhịp |
| Xanh lá | Bình thường |
| Vàng nhấp nháy | Điện cực rơi |
| Đỏ nhấp nháy | Cảnh báo |
| Đỏ sáng đứng | Cảnh báo đã được xác nhận |

## 3. Sơ đồ khối

```mermaid
flowchart LR
    subgraph DEVICE["Thiết bị đo (chạy pin)"]
        E["3 điện cực"] --> S["AD8232"]
        S -- "Tín hiệu ECG" --> MCU["ESP32-S3"]
        S -- "Báo điện cực rơi" --> MCU
        MCU --> TFT["Màn TFT<br/>ST7789"]
        MCU --> LED["LED RGB"]
        BTN["Nút bấm"] --> MCU
        BAT["Pin 2S<br/>+ hạ áp 5V"] --> MCU
    end
    MCU <-- "WiFi / MQTT TLS" --> BROKER["EMQX Cloud"]
    BROKER <--> NR["Node-RED"]
    NR --> DASH["Dashboard<br/>máy tính / điện thoại"]
```

### Luồng xử lý tín hiệu

```mermaid
flowchart LR
    A["ADC 250 Hz<br/>TB 4 lần đọc"] --> B["Lọc 0,5–40 Hz<br/>chặn 50 Hz"]
    B --> V["Vẽ TFT<br/>gửi MQTT"]
    A --> D["Pan-Tompkins<br/>tìm đỉnh R"]
    D --> F["BPM, R-R<br/>SDNN, RMSSD"]
    F --> G{"Kiểm tra<br/>cảnh báo"}
    G --> H["LED<br/>TFT<br/>MQTT"]
```

## 4. Phần cứng

| Linh kiện | Vai trò |
|---|---|
| ESP32-S3 DevKitC-1 (N16R8) | Vi điều khiển 2 nhân, WiFi |
| Module AD8232 + 3 điện cực | Khuếch đại tín hiệu ECG |
| Màn TFT 2.4" SPI 240x320 (ST7789) | Hiển thị tại chỗ |
| LED RGB catot chung + 3 điện trở 220 Ω | Báo trạng thái |
| Nút nhấn | Xác nhận cảnh báo / học lại |
| Pin 2x18650 (2S) + mạch hạ áp 5V + công tắc | Nguồn di động |

<table>
  <tr>
    <td align="center" width="33%"><img src="images/esp32.jpg" width="180"><br><sub>ESP32-S3 DevKitC-1</sub></td>
    <td align="center" width="33%"><img src="images/ad8232.jpg" width="180"><br><sub>Module AD8232</sub></td>
    <td align="center" width="33%"><img src="images/tft.png" width="180"><br><sub>TFT 2.4" ST7789</sub></td>
  </tr>
  <tr>
    <td align="center"><img src="images/led.jpg" width="180"><br><sub>LED RGB</sub></td>
    <td align="center"><img src="images/button.png" width="180"><br><sub>Nút nhấn</sub></td>
    <td></td>
  </tr>
</table>

### Sơ đồ nối dây

| Thiết bị | Chân thiết bị | ESP32-S3 |
|---|---|---|
| AD8232 | OUTPUT / LO+ / LO− | GPIO1 / GPIO2 / GPIO7 |
| AD8232 | SDN, 3.3V / GND | 3V3 / GND |
| TFT | SCK / MOSI / CS / DC / RST | GPIO12 / 11 / 10 / 9 / 8 |
| TFT | MISO (tùy chọn) | GPIO13 |
| TFT | VCC, LED / GND | 3V3 / GND |
| LED RGB | R / G / B (qua 220 Ω), K | GPIO15 / 16 / 17, GND |
| Nút nhấn | 2 chân | GPIO5, GND |
| Hạ áp | OUT+ / OUT− | 5V / GND |

## 5. Phần mềm

### Firmware (ESP32-S3)

ESP32-S3 có 2 nhân, công việc được chia để mạng chập chờn không ảnh hưởng việc đo:

| Tác vụ | Nhân | Việc |
|---|---|---|
| `samplerTask` (ưu tiên cao) | 1 | Lấy mẫu đúng 250 Hz, đẩy vào hàng đợi |
| `loop()` | 1 | Lọc, phát hiện nhịp, vẽ TFT, cảnh báo, LED, nút, đóng gói MQTT |
| `netTask` | 0 | WiFi, MQTT qua TLS, nhận lệnh |

| File | Nội dung |
|---|---|
| `config.h` | Chân, tần số lấy mẫu, ngưỡng mặc định |
| `beat_detector.h` | Pan-Tompkins rút gọn (chuyển từ bản Python) |
| `ecg_filter.h` | Bộ lọc biquad: thông cao 0,5 Hz, chặn 50 Hz, thông thấp 40 Hz |
| `display.h` | Màn TFT: sweep, chỉ số, trạng thái |
| `net.h` | WiFi, MQTT TLS, Last Will, lưu cài đặt (NVS) |
| `main.cpp` | Điều phối, máy trạng thái, logic cảnh báo |
| `secrets.example.h` | Mẫu thông tin WiFi / MQTT |

**Logic cảnh báo:** dùng bộ đếm tích lũy có trễ – giây nào vượt ngưỡng +1, không vượt −1, đủ 10 thì báo, giảm 3 thì hết báo. Vừa chống báo nhầm khi nhịp tăng thoáng qua, vừa không bỏ sót khi nhịp dao động quanh ngưỡng.

### MQTT topics

| Topic | Chiều | Nội dung |
|---|---|---|
| `ecg/dev1/wave` | Thiết bị → Dashboard | 25 mẫu/gói, 10 gói/giây |
| `ecg/dev1/vitals` | Thiết bị → Dashboard | BPM, R-R, SDNN, RMSSD, trạng thái (mỗi giây) |
| `ecg/dev1/alert` | Thiết bị → Dashboard | Bắt đầu / hết cảnh báo, xác nhận |
| `ecg/dev1/status` | Thiết bị → Dashboard | `online` / `offline` (Last Will, retained) |
| `ecg/dev1/settings` | Thiết bị → Dashboard | Ngưỡng hiện tại (retained) |
| `ecg/dev1/cmd` | Dashboard → Thiết bị | `{"hrLow":50}`, `{"hrHigh":120}`, `{"alerts":true}`, `{"ack":true}` |

### Node-RED Dashboard

Sóng được vẽ bằng canvas riêng (không dùng `ui-chart`) với bộ đệm ~0,4 s, nên sóng chạy mượt dù gói đến không đều. Có bộ canh giờ báo **mất kết nối** khi quá 5 s không có dữ liệu.



### Phần mềm desktop (Python)

Công cụ thử nghiệm ban đầu: đọc Serial, hiển thị sóng, ghi CSV, thử thuật toán Pan-Tompkins trước khi chuyển sang ESP32.

<p align="center">
  <img src="images/demo.jpg" width="480"><br>
  <sub>Sóng ECG đo thử ở giai đoạn đầu, hiển thị trên phần mềm desktop</sub>
</p>

## 6. Cấu trúc thư mục

```text
.
├── firmware/        Project PlatformIO cho ESP32-S3
├── node-red/        Flow Dashboard (ecg_dashboard_flow.json)
├── desktop/         Phần mềm Python hiển thị + ghi CSV
├── images/          Ảnh
└── README.md
```

## 7. Hướng dẫn chạy

**Firmware**
1. Mở thư mục `firmware/` bằng VS Code + PlatformIO.
2. Chép `src/secrets.example.h` thành `src/secrets.h`, điền WiFi (2.4 GHz) và tài khoản MQTT.
3. Build → Upload.

**Node-RED**
1. Cài palette `@flowfuse/node-red-dashboard`.
2. Import `node-red/ecg_dashboard_flow.json`.
3. Mở node MQTT bất kỳ → sửa Server (địa chỉ broker, cổng 8883, bật TLS) và tài khoản MQTT.
4. Deploy, Open Dashboard.

**Desktop**
1. `pip install -r desktop/requirements.txt`
2. Trong `firmware/src/config.h` đặt `SERIAL_STREAM 1`, nạp lại firmware.
3. `cd desktop` → `python main.py`

## 8. Kết quả

Thiết bị hiển thị rõ sóng ECG (thấy được sóng P, phức bộ QRS, sóng T), đếm nhịp ổn định khi ngồi yên, Dashboard chạy theo thiết bị với độ trễ khoảng nửa giây.

![Dashboard Node-RED](images/dashboard.png)
<p align="center"><sub>Dashboard Node-RED: sóng ECG trực tiếp, chỉ số, nhật ký cảnh báo và điều khiển từ xa</sub></p>

<p align="center">
  <img src="images/enclosure.png" width="400"><br>
  <sub>Vỏ hộp thiết kế 3D</sub>
</p>

### Video demo

[![Video demo](https://img.youtube.com/vi/sRDQMf83gFo/hqdefault.jpg)](https://youtu.be/sRDQMf83gFo)

## 9. Lưu ý về nguồn và nhiễu

- **An toàn:** luôn chạy bằng **pin**. Không cắm sạc điện lưới, không nối laptop đang cắm sạc khi điện cực đang dán trên người.
- WiFi phát sóng gây gai dòng điện, có thể làm tăng nhiễu tín hiệu ECG. Nếu không cần theo dõi từ xa, dùng thiết bị không kết nối mạng sẽ cho tín hiệu sạch nhất.
- Nếu cần dùng Dashboard, nên cấp **nguồn riêng cho AD8232** (LDO riêng hoặc lọc RC + tụ) để giảm nhiễu.

## 10. Giới hạn

- Đây là ECG **một chuyển đạo**: chỉ theo dõi **nhịp tim và nhịp điệu**, không phát hiện được nhồi máu cơ tim hay bệnh cấu trúc tim.
- SDNN, RMSSD đo ngắn hạn, chỉ mang tính tham khảo (độ phân giải R-R ±4 ms ở 250 Hz).
- **Thiết bị phục vụ học tập, không phải thiết bị y tế**, không dùng để chẩn đoán.

## 11. Hướng phát triển

- Mạch analog tự thiết kế (INA333 + OPA2333) để giảm nhiễu.
- Đưa Dashboard lên cloud, gửi cảnh báo qua Telegram.
- Lưu lịch sử đo để bác sĩ xem lại.

## 12. Tài liệu tham khảo

1. Analog Devices. *AD8232: Single-Lead, Heart Rate Monitor Front End – Datasheet*. URL: https://www.analog.com/media/en/technical-documentation/data-sheets/ad8232.pdf
2. SparkFun Electronics. *AD8232 Heart Rate Monitor Hookup Guide*. URL: https://learn.sparkfun.com/tutorials/ad8232-heart-rate-monitor-hookup-guide
3. J. Pan and W. J. Tompkins. "A Real-Time QRS Detection Algorithm." *IEEE Transactions on Biomedical Engineering*, vol. BME-32, no. 3, pp. 230–236, 1985. URL: https://www.robots.ox.ac.uk/~gari/teaching/cdt/A3/readings/ECG/Pan+Tompkins.pdf
4. A. Rawshani. *Clinical ECG Interpretation*. Gothenburg, Sweden: ECG Waves, 2022. URL: https://ecgwaves.com/course/the-ecg-book/
