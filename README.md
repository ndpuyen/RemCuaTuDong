# Hệ thống Rèm Cửa Tự Động Theo Ánh Sáng & Lịch Trình (SmartCurtain)

**Đồ án môn học:** Internet of Things (IoT) — **Đề tài 2**  
**Nhóm thực hiện:** Nhóm 15  
---

## 1. Phân công nhiệm vụ

| Thành viên | Vai trò | Phạm vi phụ trách chính |
| :--- | :--- | :--- |
| **Tuân (SV1)** | Sensing & Embedded | Thiết kế mạch Wokwi (ESP32, LDR, DHT22, Servo SG90, công tắc hành trình/lỗi), firmware điều khiển 0/50/100%, lọc nhiễu cục bộ, timeout kẹt 8s, khóa an toàn lưu NVS, Fallback mất mạng. |
| **Thương (SV2)** | Network & Middleware | Thiết kế MQTT Topic Map hai chiều, hoàn thiện bộ flow Node-RED 3 tab, lọc ánh sáng 3s (hủy chờ >5s), rule chống nóng DHT22, lịch giờ Việt Nam, bộ phân xử ưu tiên 5 bậc. |
| **Uyên (SV3)** | Application, QA & Tổng hợp | Thiết kế Dashboard & Datastream Blynk (V0–V5), tích hợp Telegram Bot (`/trangthai` & cảnh báo kẹt chống lặp), trang điều khiển giọng nói tiếng Việt, ma trận kiểm thử E2E, báo cáo & slide. |

---

## 2. Kiến trúc 4 tầng & Tính năng chính

Hệ thống triển khai đầy đủ kiến trúc IoT 4 tầng với luồng dữ liệu hai chiều (**Uplink / Downlink**) khép kín:

1. **Tầng 1 — Sensing / Physical (Wokwi + ESP32):**
   - Cảm biến quang trở **LDR** (`GPIO34`), cảm biến nhiệt độ – độ ẩm **DHT22** (`GPIO21`).
   - Động cơ **Servo SG90** (`GPIO18`) minh họa góc rèm: `0%` (90° – Đóng), `50%` (45° – Mở nửa), `100%` (0° – Mở hết).
   - Công tắc hành trình `MO HET` (`GPIO32`), `DONG HET` (`GPIO33`), công tắc giả lập lỗi cảm biến `LOI LDR` (`GPIO27`) và nút xác nhận xóa lỗi `RESET JAM` (`GPIO25`).
2. **Tầng 2 — Network / Connectivity:**
   - Kết nối Wi-Fi mô phỏng (`Wokwi-GUEST`) và giao tiếp **MQTT** (QoS 0, tiền tố `remcuatudong/`) qua broker `broker.hivemq.com:1883`.
3. **Tầng 3 — Middleware / Automation Engine (Node-RED):**
   - **Bộ phân xử ưu tiên 5 bậc:** Khóa kẹt an toàn (`JAMMED`) → Lệnh tay (`TTL 30s`) → Lịch trình còn hiệu lực (`TTL 60s`) → Chống nóng nhiệt độ → Tự động ánh sáng.
   - **Lọc nhiễu ánh sáng:** Đóng khi `ADC ≤ 1400`, mở khi `ADC ≥ 2200`, giữ ổn định liên tục `3 giây`; mất dữ liệu quá `5 giây` tự hủy bộ đếm chờ.
   - **Chống nóng nhiệt độ:** Đóng khi `≥ 30°C`, nhả khi `≤ 28°C`, vùng `28–30°C` giữ trạng thái (quá hạn `15 giây` tự nhả).
   - **Hẹn giờ Việt Nam (`Asia/Ho_Chi_Minh`):** Mặc định mở `06:00` / đóng `18:00`, kích hoạt 1 lần/ngày qua sổ ghi lưu bền.
   - **Fallback an toàn:** Phát nhịp tim (`ALIVE`) mỗi `2 giây`; mất tín hiệu quá `7 giây` ESP32 chuyển chế độ lọc sáng cục bộ (vẫn giữ nguyên khóa kẹt NVS).
4. **Tầng 4 — Application / Platform:**
   - **Blynk IoT** (`TMPL6FDST61cu`): Giám sát `V0–V2`, trạng thái `V4`, tách bạch thanh trượt gửi yêu cầu `V3` (`0–100%`) và độ mở phản hồi từ thiết bị `V5` (chỉ đọc).
   - **Telegram Bot** (`@smartcurtain_nhom15_bot`): Truy vấn `/trangthai` (kiểm tra độ tươi dữ liệu `≤ 7 giây`) và tự động đẩy cảnh báo `JAMMED` / `CLEARED` chống gửi lặp.
   - **Giọng nói tiếng Việt (Chrome Web Speech API):** Giao diện cục bộ tại `http://127.0.0.1:1880/smartcurtain-voice` hỗ trợ 3 nhóm khẩu lệnh (`Đóng rèm` / `Mở nửa rèm` / `Mở hết rèm` → `SET:0/50/100`), khóa chặt truy cập nội bộ (`localhost`/`127.0.0.1`).

![Sơ đồ kiến trúc 4 tầng](TaiLieu/HinhVe/architecture.png)

---

## 3. Cấu trúc thư mục

```text
RemCuaTuDong/
├── src/                    # Mã nguồn chính firmware ESP32 (main.cpp)
├── include/                # Module xử lý vị trí, chuyển động/hành trình và lọc sáng
├── diagram.json            # Sơ đồ mạch mô phỏng Wokwi
├── wokwi.toml              # Cấu hình nạp firmware cho Wokwi
├── platformio.ini          # Cấu hình build PlatformIO & cờ chế độ mô phỏng
├── DEMO_WOKWI.txt          # Hướng dẫn chi tiết thao tác demo & kiểm thử hành trình/kẹt
├── nodered/
│   ├── RemCuaTuDong.json   # Bộ flow Node-RED hợp nhất 3 tab (đã loại bỏ token)
│   ├── package.json        # Danh sách package cần cài (Blynk IoT, Telegram Bot)
│   └── settings-remcua.cjs # Cấu hình chạy Node-RED cục bộ (127.0.0.1, lưu context đĩa)
├── Start-RemCuaTuDong.cmd  # Script khởi chạy nhanh Node-RED trên Windows
├── TaiLieu/HinhVe/         # Sơ đồ kiến trúc 4 tầng, phân xử ưu tiên và lưu đồ firmware
├── test/                   # Bộ kiểm thử tự động firmware (C++) & runtime Node-RED (24/24 PASS)
└── evidence/               # Log ghi nhận bản tin MQTT thực tế (.jsonl)
```
## 4. Hướng dẫn cài đặt và chạy mô phỏng
Bước 1: Chạy Middleware (Node-RED)
Yêu cầu đã cài Node.js (LTS).

Chạy tệp Start-RemCuaTuDong.cmd ở thư mục gốc (hoặc cài gói trong nodered/package.json và import tệp nodered/RemCuaTuDong.json vào Node-RED tại http://127.0.0.1:1880).

Vì lý do bảo mật, tệp RemCuaTuDong.json chia sẻ không chứa Auth Token / Bot Token:

Mở node cấu hình Blynk (setupblynkwrite), điền Auth Token thiết bị và tích Enabled.

Nếu dùng Telegram, bật tab Telegram_SmartCurtain và nhập Bot Token của bạn.

Bấm Deploy và kiểm tra các node MQTT, Blynk, Telegram chuyển trạng thái connected.

Bước 2: Build và chạy mô phỏng ESP32 trên Wokwi
Mở thư mục dự án trong VS Code (đã cài tiện ích PlatformIO IDE và Wokwi Simulator).

Kiểm tra chế độ mô phỏng trong platformio.ini:

build_flags = -DCURTAIN_DEMO_AUTO_LIMITS=1 (mặc định): Tự xác nhận hoàn tất hai đầu hành trình theo mô hình vị trí servo để demo điều khiển mượt từ Blynk (0 → 50 → 100%) mà không cần gạt tay GPIO32/GPIO33.

build_flags = -DCURTAIN_DEMO_AUTO_LIMITS=0: Bật kiểm thử công tắc hành trình thật trên Wokwi (GPIO32/GPIO33) và cơ chế phát hiện kẹt quá hạn 8 giây (JAMMED).

Bấm PlatformIO: Build, sau đó nhấn F1 → chọn Wokwi: Start Simulator.

Bước 3: Tương tác Tầng 4
Blynk: Mở Dashboard thiết bị SmartCurtain để xem V0–V2, kéo thanh trượt V3 và quan sát phản hồi V4/V5.

Giọng nói: Mở trình duyệt Google Chrome tại địa chỉ http://127.0.0.1:1880/smartcurtain-voice, cấp quyền micro và nói "Đóng rèm", "Mở nửa rèm" hoặc "Mở hết rèm".

Telegram: Nhắn /trangthai cho bot để tra cứu trạng thái sống và đăng ký nhận cảnh báo kẹt tự động.
