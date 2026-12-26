# AGENTS.md

## 1. Project & Toolchain

`RO_Smart_Tuya_Project_esp32` là dự án Firmware **Network Co-Processor** (kiến trúc Dual-MCU) cho máy lọc nước RO làm nóng nhanh & ion kiềm kết nối **Tuya Cloud (`Region AY` — Singapore)**, đi kèm công cụ giả lập độc lập **PC Main MCU Simulator**.

- **Phần cứng mục tiêu:** `ESPRESSIF ESP32-WROOM-32E-N8` (Dual-Core Xtensa LX6, **8 MB Flash**, **520 KB SRAM — không PSRAM**, Wi-Fi 2.4 GHz + BLE 4.2).
- **Firmware SDK:** `TuyaOpen` (Apache 2.0) trên nền ESP-IDF — biên dịch qua **`tos.py` CLI trên Ubuntu / WSL2** *(cô lập SDK trong `src/tuya_bridge/` để dễ dàng port sang TuyaOS thương mại sau này nếu cần)*.
- **Host Simulator:** `Python 3.10+` (`pyserial`, `tkinter`, `pytest`) chạy trực tiếp trên Windows / Linux qua mạch USB-to-TTL `3.3V`.

## 2. Module Ownership Map

- `firmware_esp32/include/`: hằng số cấu hình toàn cục (`app_config.h`, `tuya_config.h`) và định nghĩa bảng DP chuẩn (`dp_schema.h`).
- `firmware_esp32/src/main/tuya_app_main.c`: điểm khởi chạy (`user_main()`), kiểm tra Core Dump, khởi tạo `netmgr` / `tuya_iot_init` và phân luồng Core 0 (`tuya_iot_yield`) / Core 1.
- `firmware_esp32/src/hal/`: lớp trừu tượng phần cứng duy nhất được phép chạm vào số chân GPIO và thanh ghi `UART2`.
- `firmware_esp32/src/uart_proto/`: đóng gói/giải mã khung cố định 9 byte (`0xA0...0xAF`), Ring-Buffer RX, hàng đợi TX và Retry.
- `firmware_esp32/src/dp_engine/`: RAM Device Shadow, Confirm-State, bộ lọc Deadband/Throttling/Batch và bộ chạy lịch `eco_scheduler`.
- `firmware_esp32/src/tuya_bridge/`: lớp duy nhất được phép gọi trực tiếp API của TuyaOpen SDK (`netmgr` Pairing, LAN v3.5/Cloud, DP Adapter `tuya_iot_dp_*`, `tal_time`).
- `firmware_esp32/src/reliability/`: giám sát mất giao tiếp UART qua Retry fail-fast và bộ đệm ngoại tuyến Flash (`offline_buf`).
- `firmware_esp32/src/factory_test/`: quy trình quét SSID xưởng (`tal_wifi_scan_ap`) và kiểm tra `RSSI` dây chuyền sản xuất.
- `tools/pc_mcu_simulator/`: công cụ Python giả lập Main MCU, Safety Override, Fault Injection, Packet Sniffer và bộ Unit Test `pytest`.

Đọc module cùng lớp trước khi thêm mã mới. Đặt logic đúng ở lớp hẹp nhất sở hữu trách nhiệm đó; tuyệt đối không nhúng GPIO cụ thể vào `uart_proto/` hoặc gọi trực tiếp TuyaOpen SDK từ `dp_engine/`.

## 3. Operational & Concurrency Rules

- **Giữ sạch Worktree & Phạm vi Phase:** Chỉ sửa các file thuộc phạm vi **Strict Scope** của Phase đang thực hiện; bảo toàn các thay đổi không liên quan và không sửa ngược module thuộc Phase đã PASS Gate nếu không có yêu cầu tường minh.
- **Cấm sửa vùng Vendor / Generated:** Không chỉnh sửa thủ công mã nguồn SDK/thư mục sinh tự động của TuyaOpen & ESP-IDF (`TuyaOpen/`, `vendor/`, `.build/`, `build/`, `output/`, `.log/`, `sdkconfig` sinh tự động).
- **Ranh giới Callback & Đa luồng (Core 0 $\leftrightarrow$ Core 1):** Callback sự kiện của TuyaOpen (`event_handler` trong `tuya_iot_yield`) chạy trên ngữ cảnh luồng mạng (**Core 0**) — tuyệt đối không chờ ACK UART, không gọi hàm blocking và không giữ Mutex qua lời gọi I/O; mọi tác vụ nghiệp vụ phải đẩy qua FreeRTOS Queue sang **Core 1**.
- **Tương thích NVS bền vững qua OTA:** Tên key NVS và định dạng lưu trữ (cấu hình Wi-Fi, mảng 6 byte `eco_schedule`) là persistent API; không tự ý đổi key hoặc layout byte đã phát hành nếu chưa có cơ chế migrate.
- **Bảo mật Khóa & Tài khoản:** Cấm tuyệt đối hardcode hoặc commit `UUID`, `AuthKey` (TuyaOpen Dedicated License), `LocalKey`, `secrets_local.h`, `tuya_config_local.h` hoặc mật khẩu Wi-Fi vào Git.

## 4. Coupled Contract Chain

Mọi thay đổi liên quan đến bảng DP hoặc giao thức UART 9 byte là một chuỗi liên kết chặt:

`docs/ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md` $\rightarrow$ `docs/KẾ HOẠCH TRIỂN KHAI...` & `docs/TÓM TẮT CHI TIẾT...` $\rightarrow$ `firmware_esp32/include/dp_schema.h` $\rightarrow$ `src/uart_proto/` $\rightarrow$ `src/tuya_bridge/tuya_dp_adapter.c` $\rightarrow$ `tools/pc_mcu_simulator/frame_codec.py` & `tests/test_simulator.py`.

Khi được yêu cầu thay đổi hợp đồng giao tiếp, bắt buộc cập nhật đồng bộ toàn bộ các mắt xích liên đới trong chuỗi này.

## 5. Commands

Lưu ý: Terminal mặc định trên Windows của workspace là **Windows PowerShell 5.1** (dùng `;` thay vì `&&`). Công cụ build **TuyaOpen (`tos.py`)** chạy trong môi trường **WSL2 / Ubuntu Linux**.

```powershell
# Cài đặt thư viện cho PC Main MCU Simulator (chạy từ thư mục gốc)
python -m pip install -r tools/pc_mcu_simulator/requirements.txt

# Chạy toàn bộ Unit Test cho giao thức 9 byte & Simulator
python -m pytest tools/pc_mcu_simulator/tests/test_simulator.py -v

# Khởi chạy giao diện GUI PC Main MCU Simulator
python tools/pc_mcu_simulator/main_sim.py
```

```bash
# Lệnh build/flash firmware ESP32 bằng TuyaOpen (chạy trong WSL2 / Ubuntu sau khi `. ./export.sh`)
tos.py config choice   # Chọn ESP32.config (cấu hình 8 MB Flash)
tos.py build           # Biên dịch firmware
tos.py flash           # Nạp qua UART0
tos.py monitor         # Xem log serial thời gian thực
```

## 6. Validation & Hardware Honesty

- **Thay đổi trong `tools/pc_mcu_simulator/`:** Bắt buộc chạy `pytest` đạt `100% PASS` (bao gồm toàn bộ Golden Test Vectors, resync nhiễu và Safety Override).
- **Thay đổi trong `firmware_esp32/`:** Biên dịch đạt `0 Error`, không phát sinh cảnh báo tràn stack/buffer, rà soát ngân sách SRAM và ranh giới module.
- **Thay đổi giao thức UART / DP Mapping:** Kiểm chứng cả hai đầu (`firmware_esp32/` và `pc_mcu_simulator/`).
- **Trung thực phần cứng (Hardware Honesty):** Biên dịch thành công hoặc PASS `pytest` trên máy tính **không đồng nghĩa** với đã nghiệm thu phần cứng. Trong mọi báo cáo Gate, luôn tách rõ: **(1) Những gì đã kiểm chứng tự động trên Host** và **(2) Những bài test còn chờ chạy thực tế trên kit `ESP32-WROOM-32E-N8` + mạch USB-TTL 3.3V + Smart Life App**. Không tự ý đánh dấu PASS các tiêu chí phần cứng khi chưa có kết quả đo thực tế.

## 7. Authoritative Documentation

Chi tiết kiến trúc, giao thức, bảng 26 DP, Checklist và tiêu chí Gate PASS được quản lý tập trung tại `docs/` (không sao chép lặp lại vào file này):

- **Kiến trúc, Phân vùng 8 MB, Core 0/1 & 6 Sơ đồ luồng:** `docs/TÓM TẮT CHI TIẾT LUỒNG LOGIC HOẠT ĐỘNG ESP RO IOT TUYA.md` (`v2.0`)
- **Hợp đồng UART 9 byte (ESP32 $\leftrightarrow$ Main MCU):** `docs/ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md` (`v1.0`)
- **Lộ trình từng Phase, Bảng 26 DP, Test Cases & Gate PASS:** `docs/KẾ HOẠCH TRIỂN KHAI FIRM ESP RO SMART IOT TUYA THEO TỪNG GIAI ĐOẠN.md` (`v2.0`)
- **Quy chuẩn chất lượng mã nguồn & an toàn Runtime C/Python:** `.agents/rules/code-style-and-safety.md`
