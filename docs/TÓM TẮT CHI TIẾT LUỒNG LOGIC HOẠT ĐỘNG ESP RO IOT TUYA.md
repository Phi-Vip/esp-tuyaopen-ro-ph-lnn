# TÓM TẮT CHI TIẾT KIẾN TRÚC & LUỒNG LOGIC FIRMWARE ESP32 — HỆ THỐNG MÁY LỌC NƯỚC RO IOT (TUYA)

- **Phiên bản tài liệu:** `v2.0 — Synced with TuyaOpen Plan v2.0 & UART 9-Byte Spec v1.0`
- **Phần cứng mục tiêu:** `ESPRESSIF ESP32-WROOM-32E-N8` (Dual-Core Xtensa LX6 240 MHz, 8 MB SPI Flash, 520 KB SRAM, Wi-Fi 2.4 GHz + BLE 4.2)
- **Nền tảng Firmware:** `TuyaOpen (Apache 2.0, tos.py CLI trên nền ESP-IDF)` *(lớp `src/tuya_bridge/` cô lập SDK để dễ dàng port ngược sang TuyaOS thương mại sau này nếu cần)*
- **Môi trường phát triển cô lập:** `PC Main MCU Simulator (Python UART 9-Byte Tool)` $\leftrightarrow$ `ESP32-WROOM-32E-N8 (TuyaOpen)` $\leftrightarrow$ `Smart Life App` & `Tuya Dev Platform (Region AY — Singapore)`
- **Chuẩn giao tiếp UART đã chốt:** **Khung cố định 9 byte phân nhóm theo tần suất (`0xA0 | DIR | CMD | D0 | D1 | D2 | D3 | CHK | 0xAF`, 6 nhóm `0x11, 0x13–0x17`)** — **Không dùng Heartbeat**, **không dùng MCU Main OTA**; LED trạng thái mạng nối trực tiếp `GPIO2` của ESP32; lịch `eco_schedule` (`DP 104`) lưu và chạy trực tiếp trên ESP32 (`PID: wni0br8molrcsjmo` tái sử dụng với **TuyaOpen Dedicated License**).
- **Tài liệu đặc tả giao thức UART (Single Source of Truth):** [ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md](./ĐẶC%20TẢ%20GIAO%20THỨC%20UART%20ESP32%20-%20MAIN%20MCU.md) (`v1.0`)
- **Tài liệu kế hoạch triển khai chi tiết:** [KẾ HOẠCH TRIỂN KHAI FIRM ESP RO SMART IOT TUYA THEO TỪNG GIAI ĐOẠN.md](./KẾ%20HOẠCH%20TRIỂN%20KHAI%20FIRM%20ESP%20RO%20SMART%20IOT%20TUYA%20THEO%20TỪNG%20GIAI%20ĐOẠN.md) (`v2.0`)
- **Phạm vi tài liệu hiện tại:** Hoàn thiện chi tiết **Mục I** (Kiến trúc) và **Mục II** (6 Sơ đồ luồng); **Mục III** và **Mục IV** giữ ở mức đầu mục tổng quan định hướng (nội dung Checklist, Test Cases & Gate PASS chi tiết nằm tại tài liệu kế hoạch triển khai).

---

## 📑 Mục Lục

- [I. TÓM TẮT CHI TIẾT KIẾN TRÚC VÀ LUỒNG LOGIC](#i-tóm-tắt-chi-tiết-kiến-trúc-và-luồng-logic)
  - [1. Mục Đích, Phạm Vi Cô Lập & 4 Nguyên Tắc Triển Khai](#1-mục-đích-phạm-vi-cô-lập--4-nguyên-tắc-triển-khai)
  - [2. Đặc Tả Phần Cứng Mục Tiêu (ESP32-WROOM-32E-N8) & Sơ Đồ Đấu Nối Môi Trường Test](#2-đặc-tả-phần-cứng-mục-tiêu-esp32-wroom-32e-n8--sơ-đồ-đấu-nối-môi-trường-test)
  - [3. Cấu Trúc Thư Mục, Phân Tách Module & Hợp Đồng Giao Tiếp (Zero Breaking Changes)](#3-cấu-trúc-thư-mục-phân-tách-module--hợp-đồng-giao-tiếp-zero-breaking-changes)
  - [4. Quản Lý Trạng Thái Hệ Thống (Device & Network State Machine)](#4-quản-lý-trạng-thái-hệ-thống-device--network-state-machine)
  - [5. Kiến Trúc Phân Lớp Phần Cứng (HAL - Board Abstraction cho ESP32-WROOM-32E-N8)](#5-kiến-trúc-phân-lớp-phần-cứng-hal---board-abstraction-cho-esp32-wroom-32e-n8)
  - [6. Quy Hoạch Phân Vùng Flash 8 MB (8 Phân Vùng, NVS & Wear-Leveling)](#6-quy-hoạch-phân-vùng-flash-8-mb-8-phân-vùng-nvs--wear-leveling)
  - [7. Phân Luồng Core 0, Core 1, Priority & FreeRTOS](#7-phân-luồng-core-0-core-1-priority--freertos)
- [II. SƠ ĐỒ THUẬT TOÁN — CÁC LUỒNG HOẠT ĐỘNG CHÍNH](#ii-sơ-đồ-thuật-toán--các-luồng-hoạt-động-chính)
  - [1. Sơ Đồ Luồng Khởi Động & Phân Chia Đa Luồng FreeRTOS (Boot Sequence)](#1-sơ-đồ-luồng-khởi-động--phân-chia-đa-luồng-freertos-boot-sequence)
  - [2. Sơ Đồ Luồng Giao Tiếp UART 9 Byte Non-Blocking (0xA0...0xAF, Ring-Buffer & Retry)](#2-sơ-đồ-luồng-giao-tiếp-uart-9-byte-non-blocking-0xa00xaf-ring-buffer--retry)
  - [3. Sơ Đồ Luồng Ghép Nối, Điều Khiển Đa Kênh & Bảo Mật (BLE / AP / LAN v3.4-v3.5 / Cloud)](#3-sơ-đồ-luồng-ghép-nối-điều-khiển-đa-kênh--bảo-mật-ble--ap--lan-v34-v35--cloud)
  - [4. Sơ Đồ Luồng Xử Lý DP, Confirm-State, Bộ Lọc Deadband / Throttling & Lịch Eco (RAM Shadow)](#4-sơ-đồ-luồng-xử-lý-dp-confirm-state-bộ-lọc-deadband--throttling--lịch-eco-ram-shadow)
  - [5. Sơ Đồ Luồng Giám Sát Lỗi Giao Tiếp UART & Dữ Liệu Ngoại Tuyến (Retry Fail-Fast & Offline Sync)](#5-sơ-đồ-luồng-giám-sát-lỗi-giao-tiếp-uart--dữ-liệu-ngoại-tuyến-retry-fail-fast--offline-sync)
  - [6. Sơ Đồ Luồng OTA ESP32 Dual-Slot & Auto-Rollback 60s](#6-sơ-đồ-luồng-ota-esp32-dual-slot--auto-rollback-60s)
- [III. KẾ HOẠCH TRIỂN KHAI THEO TỪNG GIAI ĐOẠN (ĐẦU MỤC TỔNG QUAN)](#iii-kế-hoạch-triển-khai-theo-từng-giai-đoạn-đầu-mục-tổng-quan)
  - [1. Giai đoạn 0 (Phase 0): Thiết Lập Hạ Tầng Tuya Dev Platform & Môi Trường Build TuyaOpen](#1-giai-đoạn-0-phase-0-thiết-lập-hạ-tầng-tuya-dev-platform--môi-trường-build-tuyaopen)
  - [2. Giai đoạn 1 (Phase 1): Dựng Khung Firmware ESP32, HAL, Partition 8 MB, Core 0/1 & Kết Nối Mạng Cơ Bản](#2-giai-đoạn-1-phase-1-dựng-khung-firmware-esp32-hal-partition-8-mb-core-01--kết-nối-mạng-cơ-bản)
  - [3. Giai đoạn 2 (Phase 2): Chuẩn Hóa UART 9 Byte & Xây Dựng PC Main MCU Simulator (Độc Lập)](#3-giai-đoạn-2-phase-2-chuẩn-hóa-uart-9-byte--xây-dựng-pc-main-mcu-simulator-độc-lập)
  - [4. Giai đoạn 3 (Phase 3): Module UART 9-Byte Non-Blocking & Luồng Điều Khiển DP (Confirm-State)](#4-giai-đoạn-3-phase-3-module-uart-9-byte-non-blocking--luồng-điều-khiển-dp-confirm-state)
  - [5. Giai đoạn 4 (Phase 4): Tối Ưu Thương Mại (RAM Shadow, Deadband/Throttling & LAN/BLE Local)](#5-giai-đoạn-4-phase-4-tối-ưu-thương-mại-ram-shadow-deadbandthrottling--lanble-local)
  - [6. Giai đoạn 5 (Phase 5): Giám Sát Lỗi UART, Ngoại Tuyến, OTA ESP32 & Factory Test Mode](#6-giai-đoạn-5-phase-5-giám-sát-lỗi-uart-ngoại-tuyến-ota-esp32--factory-test-mode)
- [IV. NGHIỆM THU CUỐI GIAI ĐOẠN CÔ LẬP & BÀN GIAO TÍCH HỢP](#iv-nghiệm-thu-cuối-giai-đoạn-cô-lập--bàn-giao-tích-hợp)
  - [1. Ma Trận Kiểm Thử End-to-End (Stress Test, Soak Test 24h & Đo Tài Nguyên)](#1-ma-trận-kiểm-thử-end-to-end-stress-test-soak-test-24h--đo-tài-nguyên)
  - [2. Hợp Đồng Giao Tiếp (Interface Contract) Bàn Giao Cho Đội Main MCU & Đội App OEM](#2-hợp-đồng-giao-tiếp-interface-contract-bàn-giao-cho-đội-main-mcu--đội-app-oem)
  - [3. Checklist Chuyển Giao Sang Giai Đoạn Tích Hợp Phần Cứng Thật & Bảo Mật Sản Xuất (Post-R&D)](#3-checklist-chuyển-giao-sang-giai-đoạn-tích-hợp-phần-cứng-thật--bảo-mật-sản-xuất-post-rd)

---

## I. TÓM TẮT CHI TIẾT KIẾN TRÚC VÀ LUỒNG LOGIC

### 1. Mục Đích, Phạm Vi Cô Lập & 4 Nguyên Tắc Triển Khai

Dự án phát triển Firmware cho module **ESPRESSIF ESP32-WROOM-32E-N8** đóng vai trò **Network Co-Processor** trong kiến trúc Dual-MCU của hệ thống **Máy Lọc Nước RO Làm Nóng Nhanh & Ion Kiềm IoT (Tuya OEM)**. Mục tiêu của giai đoạn phát triển cô lập là hoàn thiện và nghiệm thu 100% logic firmware ESP32 mà **không phụ thuộc vào tiến độ phần cứng bo công suất Main MCU** cũng như **không phụ thuộc vào tiến độ App thương hiệu riêng (OEM App)**.

#### Phạm vi cô lập (Hardware-in-the-Loop Isolation)
| Thành phần sản phẩm thực tế | Thành phần thay thế trong Giai đoạn Cô Lập | Mục tiêu kiểm chứng |
| :--- | :--- | :--- |
| **Bo công suất Main MCU** *(STM32/GD32/Nuvoton)* | **PC Main MCU Simulator** *(Tool Python riêng cho dự án, nối USB-to-TTL 3.3V qua `UART2`)* | Mô phỏng chuẩn **khung cố định 9 byte `0xA0...0xAF`** (6 nhóm trạng thái `0x11, 0x13–0x17` + lệnh `0x12/0x21/0x22`, **không dùng Heartbeat & không MCU OTA**), bảng **26 DP chuẩn (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`)**, Safety Override và Fault Injection. |
| **Ứng dụng thương hiệu riêng (OEM App)** | **Smart Life App** *(tài khoản test vùng Việt Nam / Singapore)* | Kiểm chứng BLE Auto-Discovery, AP Mode (tắt EZ Mode), LAN Control v3.5, Confirm-State, 4 mức nhiệt nóng nhanh (`40–95°C`, bước `5`), 4 mức lưu lượng (`150–1000 mL`, bước `50`), cấp pH (`1..6`, mặc định `4`), 4 tầng lõi lọc và `eco_schedule` *(BLE Local kiểm chứng tùy chọn trên TuyaOpen)*. |
| **Backend & Hệ thống giám sát** | **Tuya Dev Platform (`platform.tuya.com` — Region AY)** | Kiểm chứng Device Logs, Virtual Device, Device Debugging, tỷ lệ lọc gói tin Deadband/Throttling (`TDS`, `water_total`) và OTA Console cho ESP32. |

#### 4 Nguyên tắc triển khai bắt buộc
1. **Chia để trị (Divide and Conquer):** Tách toàn bộ hệ thống thành các bài toán độc lập (Hạ tầng Cloud $\rightarrow$ Khung ESP32 & Mạng $\rightarrow$ Chuẩn UART 9 byte & Tool giả lập $\rightarrow$ UART/DP & `eco_schedule` $\rightarrow$ Tối ưu thương mại $\rightarrow$ Lỗi UART/Offline/OTA ESP32/Factory Test), xử lý dứt điểm từng khối từ gốc đến ngọn.
2. **Module hóa & Zero Breaking Changes:** Mọi module giao tiếp với nhau qua Header Contract, FreeRTOS Queue hoặc Callback đã định nghĩa sẵn. Không nhúng logic chéo (tầng UART tuyệt đối không gọi trực tiếp API Cloud; tầng DP Engine không trực tiếp cấu hình thanh ghi phần cứng).
3. **Tư duy thiết kế chuẩn thương mại:** Tối ưu nghiêm ngặt 520 KB SRAM (không PSRAM) và 8 MB Flash của `ESP32-WROOM-32E-N8`; không ghi NVS liên tục gây mòn Flash; xử lý lỗi theo cơ chế **fail-fast** và đảm bảo **State Truthfulness (Confirm-State)**, không chắp vá tạo nợ kỹ thuật.
4. **Kiểm chứng theo cổng giai đoạn (Phased Gate Verification):** Mọi giai đoạn đều có **Checklist hạng mục**, **Kịch bản Test** và **Tiêu chí PASS định lượng** chi tiết trong tài liệu `KẾ HOẠCH TRIỂN KHAI FIRM ESP RO SMART IOT TUYA THEO TỪNG GIAI ĐOẠN.md`. Chỉ chuyển sang giai đoạn tiếp theo khi giai đoạn hiện tại đạt 100% tiêu chí PASS.

---

### 2. Đặc Tả Phần Cứng Mục Tiêu (ESP32-WROOM-32E-N8) & Sơ Đồ Đấu Nối Môi Trường Test

#### Thông số kỹ thuật cốt lõi của `ESP32-WROOM-32E-N8`
| Tham số | Thông số phần cứng | Ràng buộc thiết kế Firmware |
| :--- | :--- | :--- |
| **SoC** | ESP32-D0WD-V3 (Dual-Core Xtensa 32-bit LX6, tối đa 240 MHz) | Pin chặt mạng/TuyaOpen (`tuya_iot_yield`) lên Core 0 và nghiệp vụ UART/DP/`eco_schedule` lên Core 1. |
| **SRAM nội** | 520 KB (không có PSRAM ngoài) | Quản lý chặt Heap, cấp phát tĩnh trên BSS cho Ring-Buffer 512 B & RAM Device Shadow 26 DP; đảm bảo **`Min Free Heap >= 60 KB`** ngay cả khi chạy đồng thời Wi-Fi TLS + BLE. |
| **SPI Flash** | **8 MB (`0x800000`)** | Phân hoạch gọn thành **8 phân vùng** (Dual OTA ESP32 `ota_0`/`ota_1` mỗi slot 2.5 MB, `offline_buf` 256 KB, `coredump` 64 KB, `tuya` / `factory_nvs` 128 KB — **đã loại bỏ `mcu_ota`**, dư > 2.4 MB sạch). |
| **Không dây** | Wi-Fi 2.4 GHz (802.11 b/g/n) + Bluetooth v4.2 BR/EDR & **BLE** | Tương thích đầy đủ Tuya BLE Auto-Discovery (và đánh giá BLE Local trên TuyaOpen); tắt cứng BT Classic (ưu tiên NimBLE nếu `TuyaOpen-esp32` hỗ trợ) để tiết kiệm SRAM. |
| **Giao tiếp** | 3 bộ UART (`UART0`, `UART1`, `UART2`) | `UART0` dành cho Log/Flash; **`UART2`** dành riêng cho giao tiếp Main MCU / PC Simulator (`115200 bps, 8-N-1`, khung cố định 9 byte). |

#### Sơ đồ đấu nối vật lý trong môi trường Dev cô lập
```text
┌──────────────────────────────┐          ┌──────────────────────────────────────────┐
│      MÁY TÍNH (PC DEV)       │          │        KIT ESP32-WROOM-32E-N8            │
│                              │          │                                          │
│ [1] Serial Monitor / Flash   │◄──USB───►│ UART0 (GPIO1 TX / GPIO3 RX) — Log & Nạp  │
│                              │          │                                          │
│ [2] PC Main MCU Simulator    │          │                                          │
│     (Python UART 9-Byte)     │          │                                          │
│     ┌──────────────────┐     │          │                                          │
│     │ USB-to-TTL 3.3V  │ TX ─┼─────────►│ GPIO22 (UART2_RX)                        │
│     │ (CP2102 / FT232) │ RX ◄┼──────────┤ GPIO21 (UART2_TX)                        │
│     │                  │GND ─┼──────────┤ GND                                      │
│     └──────────────────┘     │          │ GPIO2  ──► LED Trạng Thái Mạng (Trực tiếp)│
│                              │          │ GPIO0  ◄── Nút Nhấn Dev Reset Wi-Fi (5s) │
└──────────────────────────────┘          └─────────────────────┬────────────────────┘
                                                                │ Wi-Fi 2.4GHz / BLE
                                                                ▼
                                          ┌──────────────────────────────────────────┐
                                          │ Smart Life App  ◄──►  Tuya Cloud (AY)    │
                                          │ (LAN v3.4/v3.5 / BLE / Cloud MQTT 8883)  │
                                          └──────────────────────────────────────────┘
```

> [!WARNING]
> Chân `TX`/`RX` của mạch USB-to-TTL kết nối vào `GPIO21`/`GPIO22` **bắt buộc dùng mức logic 3.3V**. Không cắm mức 5V trực tiếp vào chân GPIO của ESP32 để tránh hỏng chip. Ngoài ra `GPIO2` là strapping pin — mạch ngoài chỉ đấu LED tích cực cao (kéo xuống GND qua điện trở), không kéo lên 3.3V.

---

### 3. Cấu Trúc Thư Mục, Phân Tách Module & Hợp Đồng Giao Tiếp (Zero Breaking Changes)

Mã nguồn dự án tách thành 2 khu vực độc lập hoàn toàn (`firmware_esp32/` và `tools/pc_mcu_simulator/`):

```text
RO_Smart_Tuya_Project_esp32/
│
├── firmware_esp32/                    # Firmware ESP32-WROOM-32E-N8 (TuyaOpen)
│   ├── CMakeLists.txt                 # Cấu hình build ứng dụng cho tos.py
│   ├── app_default.config             # Cấu hình mặc định target ESP32 8MB
│   ├── partitions_8mb.csv             # Phân vùng Flash 8 MB (8 vùng)
│   ├── sdkconfig.defaults             # Cấu hình Flash 8MB, tắt BT Classic
│   ├── include/
│   │   ├── app_config.h               # Cấu hình PID, FW_VER, FIRMWARE_KEY, UART2
│   │   ├── tuya_config.h              # Macro cấu hình TuyaOpen (không chứa UUID/AuthKey)
│   │   └── dp_schema.h                # Định nghĩa 26 DP chuẩn & Bitmap lỗi
│   └── src/
│       ├── main/
│       │   └── tuya_app_main.c        # user_main(), HAL, tuya_iot_init, phân luồng Core 0/1
│       ├── hal/                       # Lớp trừu tượng phần cứng (HAL)
│       │   ├── hal_board.h/.c         # GPIO, LED mạng GPIO2, nút GPIO0 (5s)
│       │   └── hal_uart.h/.c          # Driver UART2 (2048 B) + ISR Queue
│       ├── uart_proto/                # Giao thức UART 9 byte (0xA0...0xAF)
│       │   ├── uart_parser.h/.c       # Ring-Buffer 512 B + Parser 9 byte
│       │   └── uart_tx_mgr.h/.c       # TX Queue, Timeout 500 ms, Retry x3
│       ├── dp_engine/                 # Quản lý DP, lọc dữ liệu & lịch Eco
│       │   ├── dp_shadow.h/.c         # RAM Shadow 26 DP + pending_confirm
│       │   ├── dp_filter.h/.c         # Deadband, Throttling, Batch, Flush
│       │   ├── dp_confirm.h/.c        # Confirm-State (xác nhận từ MCU)
│       │   └── eco_scheduler.h/.c     # Lịch eco_schedule (DP 104) trên ESP
│       ├── tuya_bridge/               # Lớp giao tiếp độc quyền TuyaOpen API
│       │   ├── tuya_net_mgr.h/.c      # netmgr Pairing BLE/AP, LAN v3.5, Event
│       │   ├── tuya_dp_adapter.h/.c   # Map 6 nhóm 9B <-> 26 DP (tuya_iot_dp_*)
│       │   └── tuya_time_sync.h/.c    # Đồng bộ giờ UTC+7 qua tal_time
│       ├── reliability/               # Độ tin cậy & ngoại tuyến (Phase 5)
│       │   ├── uart_comm_monitor.h/.c # Giám sát Retry fail -> bật Bit 8
│       │   └── offline_buffer.h/.c    # Ring-Buffer Flash 256 KB đồng bộ bù
│       └── factory_test/              # Kiểm thử dây chuyền (Phase 5)
│           └── factory_test.h/.c      # Quét SSID xưởng (tal_wifi_scan_ap), RSSI >= -65 dBm
│
├── tools/                             # Công cụ phát triển & kiểm thử độc lập
│   └── pc_mcu_simulator/              # Giả lập Main MCU (Python + USB-TTL)
│       ├── requirements.txt           # pyserial, pytest
│       ├── serial_protocol.py         # Driver COM + Parser cố định 9 byte
│       ├── frame_codec.py             # Encode/Decode 6 nhóm & 0x12/21/22
│       ├── virtual_purifier.py        # State máy RO, Safety & Fault Inject
│       ├── main_sim.py                # Tkinter GUI + Packet Sniffer 9B
│       └── tests/
│           └── test_simulator.py      # Unit Test tự động (pytest)
│
└── docs/                              # Tài liệu kiến trúc, UART & kế hoạch
```

#### Bảng Hợp Đồng Giao Tiếp Giữa Các Module (Module Contract)
| Module nguồn | Module đích | Cơ chế giao tiếp | Ràng buộc Zero Breaking Changes |
| :--- | :--- | :--- | :--- |
| `hal_uart` | `uart_proto` | FreeRTOS Queue (ISR $\rightarrow$ Task) | `uart_proto` không biết số chân GPIO hay thanh ghi UART cụ thể. |
| `uart_proto` | `dp_engine` | Struct `mcu_group_frame_t` qua Queue | `uart_proto` chỉ kiểm tra toàn vẹn khung 9 byte (`0xA0`, `DIR`, `CMD`, `CHK`, `0xAF`), không xử lý lọc Deadband. |
| `dp_engine` | `tuya_bridge` | API `tuya_dp_adapter_report_batch()` | `dp_engine` không gọi trực tiếp hàm SDK của TuyaOpen để dễ viết Unit Test cô lập và dễ port sang TuyaOS sau này. |
| `tuya_bridge` | `uart_proto` | `uart_tx_enqueue(CMD_0x12)` + bật `pending_confirm_mask` | Mọi lệnh điều khiển từ Cloud/LAN/BLE chỉ đẩy vào TX Queue sau khi validate dải/bước nhảy, **không** báo trạng thái giả ngay. |
| `eco_scheduler` | `uart_proto` | `uart_tx_enqueue(CMD_0x12)` | Chạy nội bộ trên ESP32 dựa vào `tuya_time_sync`, bắn lệnh `0x12` tắt/bật nóng lạnh như lệnh điều khiển chuẩn (vẫn chịu Safety Override từ Main MCU). |

---

### 4. Quản Lý Trạng Thái Hệ Thống (Device & Network State Machine)

Hệ thống tách làm **2 máy trạng thái độc lập** để sự cố mạng không bao giờ làm kẹt luồng giao tiếp UART 9 byte với Main MCU:

#### A. Máy Trạng Thái Mạng (Network State Machine — Điều khiển trực tiếp LED `GPIO2` trên ESP32)
| Trạng thái | Hành vi LED `GPIO2` (ESP32) | Điều kiện chuyển trạng thái & Hành động đi kèm |
| :--- | :--- | :--- |
| `NET_PAIRING_BLE` | Nháy nhanh (chu kỳ 250 ms) | Chưa có Wi-Fi, nhấn giữ nút `GPIO0` 5s, hoặc nhận lệnh `0x21 (D0=0x00)` từ Main MCU (ESP32 trả ACK `0x22 (D0=0x21)`). |
| `NET_PAIRING_AP` | Nháy chậm (chu kỳ 1500 ms) | Chuyển sang chế độ dự phòng AP Mode (`Hotspot SmartLife-XXXX`) hoặc nhận `0x21 (D0=0x01)`. *(EZ Mode tắt cứng).* |
| `NET_WIFI_NO_CLOUD` | Tắt hoặc nháy báo lỗi | Đã kết nối Router Wi-Fi (**LAN v3.5 `AES-128-GCM` hoạt động bình thường**) nhưng mất Internet/Cloud. |
| `NET_CLOUD_ONLINE` | Sáng đứng ổn định | Kết nối thành công Tuya Cloud Singapore (`m1/m2.tuyasg.com:8883`) $\rightarrow$ tự gửi `0x22 (D0=0x00)` hỏi đủ **6 nhóm trạng thái**, đồng bộ giờ `UTC+7` (`tal_time`) và xả `offline_buf`. |
| `NET_BLE_LOCAL_ONLY` | Nháy báo mất Wi-Fi | Tắt/mất Router Wi-Fi hoàn toàn (bắt buộc **không xóa Wi-Fi NVS** để tự reconnect); duy trì BLE Local DP *(tùy chọn theo năng lực phiên bản TuyaOpen đang dùng)*. |

#### B. Máy Trạng Thái Hệ Thống Nội Bộ (ESP32 Application State Machine)
| Trạng thái | Mô tả hoạt động |
| :--- | :--- |
| `SYS_BOOT_INIT` | Khởi tạo NVS, phân vùng KV/License (`tuya` / `factory_nvs`), HAL (`UART2`, `GPIO2`, `GPIO0`), kiểm tra Core Dump sau crash, nạp **TuyaOpen Dedicated License** (`tuya_authorize_read()` / `secrets_local.h`) và sẵn sàng gửi `0x22 (D0=0x00)` đồng bộ 6 nhóm. |
| `SYS_NORMAL_RUN` | Vận hành thuần hướng sự kiện (không Heartbeat): nhận/gửi 6 nhóm khung 9 byte, thực thi Confirm-State, bộ lọc Deadband/Throttling (`TDS`, `water_total`) và chạy `eco_scheduler` nội bộ. |
| `SYS_MCU_COMM_LOST` | Kích hoạt khi gửi lệnh `0x12` hoặc `0x22 (D0=0x00)` bị quá **3 lần Retry (fail-fast)** không nhận được phản hồi từ Main MCU $\rightarrow$ hoàn tác UI về Shadow cũ và bật **Bit 8 (`mcu_comm_lost`)** trong DP `23 (fault)` đẩy khẩn lên App; tự xóa cờ lỗi khi nhận lại bất kỳ khung 9 byte hợp lệ nào. |
| `SYS_ESP_OTA_ACTIVE` | Nhận bản cập nhật OTA cho ESP32 từ Tuya Cloud, ghi vào khe dự phòng (`ota_0`/`ota_1`), kiểm tra toàn vẹn & khởi động lại kèm **Auto-Rollback 60 giây**. |
| `SYS_FACTORY_TEST` | Kích hoạt chế độ test dây chuyền sản xuất; quét SSID chuẩn xưởng, đo `RSSI >= -65 dBm` và trả kết quả `PASS/FAIL`. |

---

### 5. Kiến Trúc Phân Lớp Phần Cứng (HAL - Board Abstraction cho ESP32-WROOM-32E-N8)

Lớp `hal/` cô lập toàn bộ cấu hình chân và ngoại vi của kit `ESP32-WROOM-32E-N8` vào 2 file (`hal_board.h/.c` và `hal_uart.h/.c`), giúp việc chuyển từ kit Dev sang PCB thương mại sau này chỉ cần sửa cấu hình chân mà không chạm vào bất kỳ dòng code nghiệp vụ nào.

| Tài nguyên phần cứng | Chân GPIO (`ESP32-WROOM-32E-N8`) | Cấu hình HAL | Ghi chú |
| :--- | :--- | :--- | :--- |
| **UART0 (Debug/Flash)** | `GPIO1` (TX0), `GPIO3` (RX0) | `115200`/`460800 bps, 8-N-1` | Dành riêng cho log hệ thống và nạp firmware; giảm mức log verbose ở bản Production. |
| **UART2 (Main MCU / PC Sim)** | `GPIO21` (TX2), `GPIO22` (RX2) | `115200 bps, 8-N-1`, RX/TX Hardware Buffer 2048 B | Gắn Event Queue trực tiếp từ UART ISR để đọc non-blocking, không dùng polling. |
| **LED Trạng Thái Mạng** | `GPIO2` (Output, Active High) | Điều khiển qua Timer mềm trong `hal_board` | Nối trực tiếp trên ESP32 (không cần Main MCU làm trung gian). *Lưu ý strapping pin: chỉ đấu kéo xuống GND qua trở.* |
| **Nút Reset Wi-Fi (Dev)** | `GPIO0` (Input, Pull-up) | Debounce 50 ms, nhấn giữ 5s | Cho phép test Reset Wi-Fi trực tiếp trên kit ngoài lệnh `0x21` từ Main MCU / PC Simulator. |

---

### 6. Quy Hoạch Phân Vùng Flash 8 MB (8 Phân Vùng, NVS & Wear-Leveling)

Dự án khai thác **8 MB SPI Flash (`0x800000`)** của `ESP32-WROOM-32E-N8` bằng file `partitions_8mb.csv` gồm **8 phân vùng** (đã loại bỏ hoàn toàn `mcu_ota` 1 MB do không triển khai MCU Main OTA).

> [!IMPORTANT]
> Đã đối chiếu trực tiếp mã nguồn `TuyaOpen-esp32` (`tkl_flash.c`): `tkl_flash` tìm phân vùng label `"tuya"` (`data, 0xAA`) và cấp tối thiểu `0x22000` (`136 KB`) cho Key + KV + UF; do đó phân vùng `"tuya"` được bố trí **`256 KB` (`0x40000`) tại `0x7C0000`** để khớp layout 8 MB của SDK và dư biên an toàn.

| Tên Phân Vùng | Type / SubType | Offset (Hex) | Size (Hex) | Size (KB) | Chức năng chi tiết |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `nvs` | `data` / `nvs` | `0x009000` | `0x010000` | 64 KB | Lưu cấu hình Wi-Fi, lịch `eco_schedule` (`DP 104`) và các cờ trạng thái ít thay đổi. |
| `otadata` | `data` / `ota` | `0x019000` | `0x002000` | 8 KB | Quản lý khe đang chạy (`ota_0` / `ota_1`) và cơ chế **Auto-Rollback 60 giây** nếu firmware mới crash hoặc không nối được Cloud. |
| `phy_init` | `data` / `phy` | `0x01B000` | `0x001000` | 4 KB | Dữ liệu hiệu chuẩn RF/PHY cho ăng-ten Wi-Fi và BLE. |
| `ota_0` | `app` / `ota_0` | `0x020000` | `0x280000` | 2,560 KB | **Khe Firmware ESP32 chính (2.5 MB):** Dư dả cho TuyaOpen + BLE + TLS + toàn bộ module ứng dụng. |
| `ota_1` | `app` / `ota_1` | `0x2A0000` | `0x280000` | 2,560 KB | **Khe Firmware ESP32 dự phòng (2.5 MB):** Nhận gói OTA mới cho ESP32 mà không ảnh hưởng bản đang chạy. |
| `offline_buf` | `data` / `0x41` | `0x620000` | `0x040000` | 256 KB | **Bộ đệm ngoại tuyến (Ring-Buffer Flash):** Lưu sự kiện rò rỉ, tổng nước chốt phiên/ngày, reset lõi khi mất mạng (ghi xoay vòng chống mòn Flash). |
| `coredump` | `data` / `coredump` | `0x660000` | `0x010000` | 64 KB | **Hộp đen (Core Dump):** Ghi trạng thái RAM, Stack và thanh ghi CPU khi xảy ra Fatal Error/Crash phục vụ điều tra lỗi. |
| `tuya` | `data` / `0xaa` | `0x7C0000` | `0x040000` | 256 KB | **Phân vùng License & TuyaOpen KV:** Lưu cặp **TuyaOpen Dedicated License** (`UUID` / `AuthKey` độc lập từng máy) và dữ liệu KV khớp `TuyaOpen-esp32` (`tkl_flash.c`). |

**Bản đồ địa chỉ Flash 8 MB trực quan:**
```text
0x000000 ┤ [Bootloader & Partition Table — mặc định ESP-IDF]
0x009000 ┤ nvs            64 KB  (Wi-Fi, TuyaOpen Config & eco_schedule)
0x019000 ┤ otadata         8 KB  (OTA Slot & Auto-Rollback 60s)
0x01B000 ┤ phy_init        4 KB  (RF Calibration)
0x01C000 ┤ [16 KB Alignment Padding]
0x020000 ┤━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━┓
         │  ota_0       2,560 KB (2.5 MB — ESP32 Slot 0)   ┃
0x2A0000 ┤━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━┫
         │  ota_1       2,560 KB (2.5 MB — ESP32 Slot 1)   ┃
0x520000 ┤━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━┛
0x520000 ┤ [1,024 KB trống chưa phân vùng — đã bỏ mcu_ota]
0x620000 ┤ offline_buf    256 KB (Ring-Buffer dữ liệu mất mạng)
0x660000 ┤ coredump        64 KB (Hộp đen Crash)
0x670000 ┤ [1,344 KB trống chưa phân vùng]
0x7C0000 ┤ tuya           256 KB (TuyaOpen UUID / AuthKey / KV — khớp TuyaOpen-esp32)
0x800000 ┤ [Hết Flash 8 MB — dư > 2.3 MB sạch]
```

> [!TIP]
> **Nguyên tắc chống mòn Flash (Flash Wear-Leveling):** Dữ liệu cảm biến biến thiên (`tds_in`, `tds_out`) và trạng thái tức thời **chỉ lưu trên RAM Device Shadow**, tuyệt đối không ghi xuống NVS. Phân vùng `offline_buf` chỉ ghi xoay vòng theo block khi mất mạng và có sự kiện quan trọng (`water_total` chốt phiên, `fault`, sự kiện reset lõi).

> [!WARNING]
> Trong giai đoạn Dev cô lập, **giữ mở Flash và cổng Debug**. Trước khi chuyển sang sản xuất hàng loạt (PVT/MP), bắt buộc bật **Secure Boot V2** và **Flash Encryption (`AES-256-XTS`)** để khóa cứng phân vùng `tuya` / `factory_nvs` và `nvs`.

---

### 7. Phân Luồng Core 0, Core 1, Priority & FreeRTOS

`ESP32-WROOM-32E-N8` có kiến trúc **2 nhân đối xứng (SMP Dual-Core)** không có PSRAM ngoài. Việc phân lõi rõ ràng loại bỏ hoàn toàn nguy cơ rớt gói UART 9 byte khi Wi-Fi/TLS tải nặng hoặc gián đoạn BLE khi xử lý dữ liệu cảm biến.

#### Nguyên tắc phân lõi (Core Affinity Strategy)
- **Core 0 (`PRO_CPU` — Network & Radio Core):** Dành trọn cho Wi-Fi Driver, LwIP TCP/IP, BLE Controller/Host, luồng **`task_tuya_iot`** chạy vòng lặp **`tuya_iot_yield(&client)`** cùng các dịch vụ mạng của **TuyaOpen** (`netmgr`, MQTT TLS 8883, LAN `tuya_lan.c` TCP 6668 / UDP 6666–6667, BLE Pairing, OTA ESP32) và FreeRTOS Timer. **Cấm** chạy tác vụ xử lý nặng của ứng dụng trên Core 0.
- **Core 1 (`APP_CPU` — Application & Protocol Core):** Dành riêng cho toàn bộ các task nghiệp vụ máy lọc nước (UART2 9-byte RX/TX, DP Engine/Shadow/Filter/Confirm/`eco_scheduler`, Offline Sync, Giám sát tài nguyên).

#### Bảng quy hoạch Task FreeRTOS, Core, Priority & Ngân sách RAM

| Tên Task | Core | Priority | Stack Size | Chu kỳ / Kích hoạt | Nhiệm vụ chính |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `wifi` / `ble_ctrl` *(ESP-IDF)* | Core 0 | 23 / 22 | Mặc định SDK | Event / ISR | Xử lý vật lý Wi-Fi 2.4 GHz và BLE 4.2. |
| `tiT` (LwIP) & `task_tuya_iot` *(TuyaOpen)* | Core 0 | 18 – 10 | Mặc định SDK / 6 KB | Event-driven / `tuya_iot_yield()` | Duy trì `netmgr`, MQTT TLS 8883, LAN v3.5 (`AES-128-GCM`), BLE Pairing & OTA ESP32 (`tkl_ota`). *(Đã kiểm chứng thực tế `wm_iot >= 2 KB` với `MBEDTLS_DYNAMIC_BUFFER=y`).* |
| **`task_uart_rx`** | **Core 1** | **12** | **4 KB** | UART2 ISR Queue | Đọc byte từ `UART2` vào Ring-Buffer tĩnh 512 B, chạy Parser 9 byte (`0xA0...0xAF`), kiểm tra `DIR`/`CMD`/`CHK`/`0xAF` cho `{0x11, 0x13–0x17, 0x21}`, báo ACK cho `uart_tx_mgr` và đẩy `mcu_group_frame_t` sang `dp_engine`. |
| **`task_uart_tx`** | **Core 1** | **11** | **3 KB** | TX Command Queue | Đóng khung 9 byte (`0x12`, `0x22`), phát `UART2`; quản lý ACK timeout 500 ms, **Retry tối đa 3 lần** cho `0x12` (không xung đột Heartbeat); fail-fast hoàn tác Shadow & bật cờ `Bit 8`. |
| **`task_dp_engine`** | **Core 1** | **9** | **6 KB** | Event Queue / 1s | Quản lý RAM Device Shadow 26 DP + `pending_confirm_mask`, thực thi **Confirm-State**, chạy bộ lọc **Deadband/Throttling (`TDS`, `water_total`) + Inactivity Trailing Flush (30s)**, chạy `eco_scheduler` (DP 104) và gọi `tuya_bridge` đẩy Batch DP. |
| **`task_sys_monitor`** | **Core 1** | **6** | **3 KB** | Định kỳ 1 giây | Xả `offline_buf` khi Online, quản trị trạng thái lỗi `Bit 8`, in log `Free Heap`, `Min Free Heap`, `Stack Watermark` & tỷ lệ tiết kiệm băng thông mỗi 30s *(không phát Heartbeat)*. |

#### Quy tắc đồng bộ hóa & kiểm soát tài nguyên FreeRTOS
1. **Giao tiếp hoàn toàn qua Queue / EventGroup:** Truy cập vào `device_shadow_t` bắt buộc đi qua FreeRTOS Mutex (`xSemaphoreCreateMutex`, timeout `pdMS_TO_TICKS(100)`).
2. **Không giữ Mutex qua lời gọi Blocking:** Tuyệt đối không giữ Mutex khi đang gọi API mạng Cloud hoặc chờ ACK UART để tránh **Priority Inversion** và **Deadlock**.
3. **Ngân sách RAM an toàn (520 KB SRAM):** Tổng stack cố định của 4 task ứng dụng trên Core 1 là **16 KB**, cấp phát tĩnh BSS cho Ring-Buffer & Shadow 26 DP, đảm bảo **`Min Free Heap >= 60 KB`** ngay cả lúc đang đồng thời chạy **Wi-Fi MQTT TLS + BLE Advertising/GATT**.
4. **Giám sát Watchdog (TWDT):** Bật Task Watchdog Timer (`10s`) cho các task chính và theo dõi `uxTaskGetStackHighWaterMark()` xuyên suốt quá trình kiểm thử.

---

## II. SƠ ĐỒ THUẬT TOÁN — CÁC LUỒNG HOẠT ĐỘNG CHÍNH

### 1. Sơ Đồ Luồng Khởi Động & Phân Chia Đa Luồng FreeRTOS (Boot Sequence)

```text
                     [🔌 CẤP NGUỒN / RESET ESP32-WROOM-32E-N8]
                                         │
                                         ▼
                     ┌───────────────────┴───────────────────┐
                     │ ⚙️ user_main() — Khởi Tạo Cơ Bản      │
                     │ 1. Khởi tạo NVS, vùng KV/License tuya │
                     │ 2. Kiểm tra Coredump (nếu vừa Crash)  │
                     │ 3. Khởi tạo HAL (UART2, GPIO2, GPIO0) │
                     │ 4. Nạp TuyaOpen License + PID + netmgr│
                     │ 5. Nạp eco_schedule NVS & RAM Shadow  │
                     └───────────────────┬───────────────────┘
                                         │
                   ┌─────────────────────┴─────────────────────┐
                   │        PHÂN LUỒNG 2 NHÂN FREERTOS         │
                   ▼                                           ▼
     ╔═══════════════════════════╗               ╔═══════════════════════════╗
     ║    CORE 0 (PRO_CPU)       ║               ║    CORE 1 (APP_CPU)       ║
     ║  TuyaOpen & Radio Stack   ║               ║  Application & Protocol   ║
     ╠═══════════════════════════╣               ╠═══════════════════════════╣
     ║ • Wi-Fi 2.4GHz + BLE 4.2  ║               ║ • task_uart_rx  (Prio 12) ║
     ║ • netmgr: BLE / AP Mode   ║               ║ • task_uart_tx  (Prio 11) ║
     ║ • task_tuya_iot (yield)   ║               ║ • task_dp_engine(Prio 9)  ║
     ║ • LAN v3.5 / MQTT (8883)  ║               ║ • task_sys_mon  (Prio 6)  ║
     ║ • ESP32 OTA + Rollback 60s║               ║   (Heap / Offline / Log)  ║
     ╚═════════════╤═════════════╝               ╚═════════════╤═════════════╝
                   │                                           │
                   │ (LED GPIO2 phản ánh trực tiếp             │
                   │  trạng thái mạng từng bước)               │
                   └─────────────────────┬─────────────────────┘
                                         ▼
                   ┌───────────────────────────────────────────┐
                   │ 🔄 KHI VÀO NET_CLOUD_ONLINE (REGION AY)   │
                   │ • Bật force_sync_all & gửi 0x22 (D0=0x00) │
                   │   -> Main MCU trả đủ 6 nhóm (0x11, 0x13–17)│
                   │      (khuyến nghị giãn cách 50–100 ms)    │
                   │ • Đồng bộ giờ UTC+7 (tuya_time_sync)      │
                   │   -> Mở khóa lịch eco_schedule trên ESP32 │
                   │ • Xả bù sự kiện từ offline_buf (256 KB)   │
                   │ • Vào vận hành thuần sự kiện (no Heartbeat)│
                   └───────────────────────────────────────────┘
```

---

### 2. Sơ Đồ Luồng Giao Tiếp UART 9 Byte Non-Blocking (0xA0...0xAF, Ring-Buffer & Retry)

*(Chi tiết đặc tả từng byte, quy ước scale `× 10 mL`, Timing Contract & 13 Golden Test Vectors xem tại **`ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md`**)*

Khung gói tin cố định duy nhất **9 byte** (`115200 bps, 8-N-1, 3.3V`, thời gian truyền `0.78 ms/khung`):
```text
+--------+--------+--------+------+------+------+------+--------------------+--------+
| B0     | B1     | B2     | B3   | B4   | B5   | B6   | B7                 | B8     |
+--------+--------+--------+------+------+------+------+--------------------+--------+
| 0xA0   | DIR    | CMD    | D0   | D1   | D2   | D3   | CHK = Sum(B1..B6)  | 0xAF   |
| Header | 01/02  | Command|      Payload 4 byte       |       & 0xFF       | Tail   |
+--------+--------+--------+------+------+------+------+--------------------+--------+
```
- `DIR = 0x01`: Main MCU $\rightarrow$ ESP32 (**6 nhóm trạng thái**: `0x11` Trạng thái/pH/Lỗi, `0x13` 4 mức nhiệt nóng nhanh, `0x14` TDS, `0x15` 4 mức lưu lượng nóng nhanh, `0x16` 4 tầng lõi, `0x17` Tổng nước + `0x21` Reset Wi-Fi).
- `DIR = 0x02`: ESP32 $\rightarrow$ Main MCU (`0x12`: Điều khiển & cài đặt `D0=0x01..0x08`, `0x22`: Query 6 nhóm `D0=0x00` / ACK Reset Wi-Fi `D0=0x21` — **không dùng Heartbeat**).

Luồng nhận (RX Parser) và truyền có Retry (TX Queue):
```text
[LUỒNG NHẬN — task_uart_rx (Core 1, Prio 12)]
  UART2 Hardware ISR ──► Event Queue ──► Ghi vào Ring-Buffer tĩnh (512 B trên BSS)
                                                │
                                                ▼
  ┌────────────────────────────────────────────────────────────────────────────┐
  │                  PARSER KHUNG CỐ ĐỊNH 9 BYTE (NON-BLOCKING)                │
  │  Tìm byte[0] == 0xA0 & đủ 9 byte ──► Kiểm tra đồng thời 4 điều kiện:       │
  │   (1) DIR == 0x01  (2) CMD ∈ {0x11,0x13,0x14,0x15,0x16,0x17,0x21}          │
  │   (3) byte[8] == 0xAF  (4) CHK == Sum(byte[1..6]) & 0xFF                   │
  │          ▲                                                                 │
  │          └────────── (Sai bất kỳ điều kiện nào: trượt 1 byte resync) ──────┤
  └────────────────────────────────────────────────────────┬───────────────────┘
                                                           │ Khung 9 byte hợp lệ
                                                           ▼
                              ┌────────────────────────────┴─────────────────────────┐
                              ▼                                                      ▼
                  [0x11, 0x13, 0x14, 0x15, 0x16, 0x17]                      [0x21 Reset Wi-Fi]
                  • Xóa cờ lỗi Bit 8 (mcu_comm_lost) nếu đang bật           • Đẩy ngay ACK 0x22 (D0=0x21)
                  • Báo ACK nếu uart_tx_mgr đang chờ 0x12                   • Gọi tuya_net_mgr xóa Wi-Fi
                  • Đẩy mcu_group_frame_t vào task_dp_engine                  vào BLE (D0=0) / AP (D0=1)

[LUỒNG TRUYỀN — task_uart_tx (Core 1, Prio 11)]
  Lệnh điều khiển/cài đặt (0x12) / Query & ACK (0x22) ──► TX Queue (FIFO)
                                                               │
                                                               ▼
                                                   Đóng khung 9B + Tính CHK
                                                               │
                                                               ▼
                                                       Phát qua UART2 TX
                                                               │
                                                ❓ Có phải lệnh điều khiển 0x12?
                                                  ├─ Không ──► Xong, lấy lệnh kế tiếp
                                                  └─ Có    ──► Chờ khung xác nhận (500 ms)
                                                               (0x11 / 0x13 / 0x15 / 0x16 khớp đích
                                                                HOẶC có cờ fault Safety Override)
                                                                 ├─ Khớp ──► Thành công
                                                                 └─ Hết hạn ──► Retry (tối đa 3 lần)
                                                                                 └─ Hết 3 lần: Fail-Fast
                                                                                    + Report Shadow cũ về App
                                                                                    + Bật Bit 8 (mcu_comm_lost)
```

---

### 3. Sơ Đồ Luồng Ghép Nối, Điều Khiển Đa Kênh & Bảo Mật (BLE / AP / LAN v3.4-v3.5 / Cloud)

```text
[1. GHÉP NỐI (PAIRING & PROVISIONING)]
  Nhấn giữ nút GPIO0 5s HOẶC nhận lệnh 0x21 từ Main MCU (ESP32 trả ACK 0x22 D0=0x21)
        │
        ▼
  Xóa Wi-Fi NVS cũ ──► hal_board lái trực tiếp LED GPIO2 nháy nhanh 250 ms
        │
        ├─ Ưu tiên 1: BLE Auto-Discovery (Phát Advertising chứa PID + MAC mã hóa)
        │    └─ Smart Life tự bật pop-up ──► Truyền SSID/Pass/Token qua BLE GATT (AES-128)
        │
        └─ Dự phòng: Wi-Fi AP Mode (LED GPIO2 nháy chậm 1500 ms)
             └─ ESP32 phát Hotspot SmartLife-XXXX ──► Nhận cấu hình Wi-Fi
             (⚠️ Wi-Fi EZ Mode / SmartConfig bị TẮT CỨNG trong bản build thương mại)

[2. PHÂN XỬ ĐƯỜNG TRUYỀN ĐIỀU KHIỂN ĐA KÊNH (DUAL-PATH ARBITRATION)]
  Người dùng thao tác trên Smart Life App (VD: switch_hot, ph_power_level, temp_level, volume_level)
        │
        ├──► [Kênh 1 — LAN Nội Bộ] TCP Port 6668 + UDP 6666/6667 (ESP32 < 50 ms)
        │      • Khóa cứng Tuya LAN Protocol v3.5 (`tuya_lan.c`, AES-128-GCM + Nonce + Seq)
        │      • Cấm hạ cấp xuống v3.3 (ECB)
        │      • Vẫn chạy bình thường khi rút dây Internet (WAN)
        │
        ├──► [Kênh 2 — Cloud MQTT] m1/m2.tuyasg.com Port 8883 (TLS 1.2/1.3 + HMAC-SHA256)
        │      • Tự kích hoạt khi LAN timeout hoặc điện thoại dùng 4G/5G
        │      • Tự nối lại bằng Exponential Backoff + Jitter
        │
        └──► [Kênh 3 — BLE Local Fallback (Tùy chọn trên TuyaOpen)]
               • Khi Router Wi-Fi tắt/hỏng: bắt buộc KHÔNG xóa Wi-Fi NVS để tự reconnect
               • BLE Local DP kích hoạt nếu phiên bản TuyaOpen hỗ trợ & đủ SRAM (>= 60 KB)
               • Mọi lệnh từ các kênh đều đi chung đường ống Confirm-State (0x12 -> 0x11/0x13/0x15/0x16)
```

---

### 4. Sơ Đồ Luồng Xử Lý DP, Confirm-State, Bộ Lọc Deadband / Throttling & Lịch Eco (RAM Shadow)

```text
[CHIỀU XUỐNG — CONFIRM-STATE & LỊCH ECO NỘI BỘ (CHỐNG TRẠNG THÁI GIẢ)]
  App gửi lệnh DP (DP 15,17-21,30,101-102,105-112) HOẶC eco_scheduler tới giờ ngủ/thức
        │
        ├─ Nếu là DP 104 (eco_schedule 6B Raw): Validate -> Lưu NVS -> Xác nhận lại App (không gửi UART)
        │
        └─ Nếu là lệnh điều khiển / cài đặt (DP 15,17-21,30,101-102,105-112):
              tuya_dp_adapter kiểm tra Min/Max/Step & KHÔNG tự báo trạng thái giả lên App!
              ──► Bật pending_confirm_mask trong RAM Shadow
              ──► Đóng khung 9B 0x12 (VD: bật nóng A0 02 12 01 01 00 00 16 AF) ──► Main MCU
                    │
                    ▼
              Main MCU kiểm tra điều kiện an toàn (Safety Override) & dải tham số
                    ├─ ✅ Hợp lệ & An toàn: Thực thi ──► Trả 1 khung 0x11 / 0x13 / 0x15 / 0x16 thật
                    └─ ❌ Nguy hiểm (Nước yếu E2 Bit 2) / Sai tham số: Từ chối ──► Trả khung thật cũ
                          (VD 0x11: FLAGS switch_hot=0, ph_power_level=4, fault=0x0004)
                    │
                    ▼
              ESP32 nhận 0x11/0x13/0x15/0x16 ──► Cập nhật mcu_actual
              ──► Thấy pending_confirm_mask bật ──► FORCE-REPORT trạng thái THẬT lên App (< 500 ms)
                  (Kể cả khi mcu_actual == cloud_reported) ──► Xóa pending_confirm_mask

[CHIỀU LÊN — BỘ LỌC DEADBAND, THROTTLING, BATCH & INACTIVITY TRAILING FLUSH]
  Main MCU gửi 6 nhóm khung 9 byte (0x11, 0x13, 0x14, 0x15, 0x16, 0x17)
        │
        ▼
  task_dp_engine khóa Mutex Shadow (100 ms), cập nhật mcu_actual & đánh giá qua dp_filter:
        │
        ├──► [URGENT BYPASS — < 500 ms]
        │      • 0x11 (DP 101,21,15,30, ph_power_level, fault), 0x13 (temp_level_1..4),
        │        0x15 (volume_level_1..4), 0x16 reset về 100%,
        │        HOẶC pending_confirm_mask / force_sync_all đang bật
        │
        └──► [DEADBAND + THROTTLING — CHỐNG BÃO GÓI TIN CẢM BIẾN]
               • 0x14 (TDS): Deadband |ΔTDS| >= 3 ppm, Throttling 15–30 giây
               • 0x17 (water_total): Change-Only >= 1 L, gom Batch cùng 0x14 (15–30 giây)
               • 0x16 (4 lõi lọc): Change-Only >= 1%
               • Sau 30s ngừng nhận biến động 0x14 (kết thúc phiên lọc):
                 Kích hoạt INACTIVITY TRAILING FLUSH chốt giá trị TDS & water_total cuối cùng
               • Gom chung vào 1 mảng dp_obj_t[] (Batch Coalescing) ──► tuya_iot_dp_obj_report() & cập nhật Shadow
```

---

### 5. Sơ Đồ Luồng Giám Sát Lỗi Giao Tiếp UART & Dữ Liệu Ngoại Tuyến (Retry Fail-Fast & Offline Sync)

```text
[1. GIÁM SÁT LỖI GIAO TIẾP UART KHÔNG DÙNG HEARTBEAT]
  ESP32 gửi lệnh điều khiển 0x12 (hoặc đồng bộ khởi tạo 0x22 D0=0x00) sang Main MCU
        │
        ▼
  ❓ Nhận được khung xác nhận hợp lệ trong 500 ms (tối đa 1 lần đầu + 3 lần Retry)?
    ├─ ✅ Có    ──► Xóa cờ Bit 8 (mcu_comm_lost) nếu trước đó đang bật ──► Hoạt động bình thường
    └─ ❌ Không ──► Fail-Fast (không treo TX Queue):
                    1. Hoàn tác UI App về trạng thái Shadow gần nhất (tránh nút bị kẹt giả)
                    2. Tự tổng hợp bật Bit 8 (`mcu_comm_lost`) trong DP 23 `fault` đẩy khẩn lên App
                    3. Tự động xóa Bit 8 ngay khi nhận lại bất kỳ khung 9 byte hợp lệ nào từ Main MCU

[2. BỘ ĐỆM DỮ LIỆU NGOẠI TUYẾN (OFFLINE RING-BUFFER 256 KB)]
  Sự kiện quan trọng phát sinh (Chốt water_total phiên/ngày, Cảnh báo rò rỉ fault, Reset lõi lọc)
        │
        ▼
  ❓ Đang ở trạng thái NET_CLOUD_ONLINE?
    ├─ ✅ Có    ──► Đẩy trực tiếp lên Tuya Cloud
    └─ ❌ Không ──► Gắn mốc thời gian nội bộ (từ tuya_time_sync UTC+7)
                    ──► Ghi xoay vòng (wear-leveling) vào phân vùng `offline_buf` (256 KB)
                          │
                          ▼
                    (Khi có mạng Wi-Fi + Cloud trở lại)
                          │
                          ▼
                    task_sys_monitor đọc tuần tự FIFO từ `offline_buf`
                    ──► Đẩy bù lên Tuya Cloud (có giãn cách chống nghẽn)
                    ──► Xác nhận gửi xong ──► Cập nhật con trỏ đọc Ring-Buffer
```

---

### 6. Sơ Đồ Luồng OTA ESP32 Dual-Slot & Auto-Rollback 60s

```text
[Tuya OTA Console] Phát hành bản Firmware ESP32 mới (kèm Version & Checksum)
        │
        ▼
1️⃣ Core 0 (TuyaOpen OTA — TUYA_EVENT_UPGRADE_NOTIFY / tkl_ota) nhận thông báo & tải gói qua HTTPS/TLS
        │
        ▼
2️⃣ Ghi tuần tự vào khe dự phòng (`ota_1` nếu đang chạy `ota_0`, và ngược lại — mỗi khe 2.5 MB)
   • Đường UART 9 byte với Main MCU không bị gián đoạn; Main MCU vẫn bảo vệ phần cứng độc lập
        │
        ▼
3️⃣ Xác thực toàn vẹn Image (SHA256 / Header / Signature)
   ├─ ❌ Sai Checksum ──► Hủy OTA, giữ nguyên khe đang chạy, báo lỗi lên Cloud
   └─ ✅ Hợp lệ       ──► Cập nhật `otadata` (đánh dấu PENDING_VERIFY) & Reboot ESP32
        │
        ▼
4️⃣ 🛡️ CỬA SỔ TỰ KIỂM CHỨNG AUTO-ROLLBACK (60 GIÂY)
   • ESP32 khởi động vào firmware mới, kiểm tra kết nối Wi-Fi + Cloud + UART2 ổn định
   ├─ ✅ Ổn định trong 60s ──► Gọi `esp_ota_mark_app_valid_cancel_rollback()` & báo hoàn tất OTA
   └─ ❌ Crash / Mất Cloud ──► Bootloader tự động quay về khe firmware cũ ổn định (Zero-Brick)
```

> [!NOTE]
> Hệ thống **không triển khai MCU Main OTA** — chỉ sử dụng **OTA ESP32 Dual-Slot (`ota_0`/`ota_1`)** để giữ giao thức UART 9 byte siêu gọn nhẹ và tiết kiệm hoàn toàn 1 MB Flash.

---

## III. KẾ HOẠCH TRIỂN KHAI THEO TỪNG GIAI ĐOẠN (ĐẦU MỤC TỔNG QUAN)

> [!NOTE]
> Phần này chỉ trình bày **khung đầu mục tổng quan** để nắm nhanh lộ trình. Toàn bộ **Checklist chi tiết, Bảng 26 DP Schema, Kịch bản kiểm thử (Test Cases) và Tiêu chí PASS (Gate 0 $\rightarrow$ Gate 5)** được quản lý tập trung tại:
> - **`KẾ HOẠCH TRIỂN KHAI FIRM ESP RO SMART IOT TUYA THEO TỪNG GIAI ĐOẠN.md`** (`v2.0 — TuyaOpen`)
> - **`ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md`** (`v1.0` — Đặc tả giao thức UART 9 byte dùng chung cho đội ESP32 & đội Main MCU)

### 1. Giai đoạn 0 (Phase 0): Thiết Lập Hạ Tầng Tuya Dev Platform & Môi Trường Build TuyaOpen
- Tái sử dụng Product Water Purifier (`PID: wni0br8molrcsjmo`), chốt **26 DP chuẩn** (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112` gồm 4 mức nhiệt & 4 mức lưu lượng nóng nhanh và `ph_power_level 1..6`), kiểm thử Virtual Device, lấy **TuyaOpen Dedicated License (`UUID`/`AuthKey`)**, dựng **TuyaOpen (`tos.py` CLI + ESP-IDF)** cho `ESP32-WROOM-32E-N8` (8 MB), chạy thử `apps/tuya_cloud/switch_demo` và xác minh mạch USB-to-TTL 3.3V.

### 2. Giai đoạn 1 (Phase 1): Dựng Khung Firmware ESP32, HAL, Partition 8 MB, Core 0/1 & Kết Nối Mạng Cơ Bản
- Dựng cấu trúc ứng dụng TuyaOpen trong `firmware_esp32/` (`CMakeLists.txt`, `app_default.config`, `tuya_config.h`), `partitions_8mb.csv` (**8 phân vùng, đã bỏ `mcu_ota`**, khớp `TuyaOpen-esp32`), `hal/` (LED mạng trực tiếp `GPIO2`, nút `GPIO0` 5s, `UART2`), phân luồng Core 0 (`task_tuya_iot` / `tuya_iot_yield`) / Core 1, ghép nối BLE Auto-Discovery + AP Mode (tắt cứng EZ Mode), đồng bộ giờ `UTC+7` qua `tal_time` và hộp đen Core Dump.

### 3. Giai đoạn 2 (Phase 2): Chuẩn Hóa UART 9 Byte & Xây Dựng PC Main MCU Simulator (Độc Lập)
- Áp dụng đặc tả khung cố định 9 byte tại `ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md` (6 nhóm `0x11, 0x13–0x17`, bỏ Heartbeat) và hoàn thiện bộ công cụ `tools/pc_mcu_simulator/` (Python + `pyserial` + Tkinter GUI + Packet Sniffer + Validate 4 mức nhiệt/lưu lượng + Safety Override + Fault Injection + `pytest`). *(Đã PASS Gate 2 — giữ nguyên 100%.)*

### 4. Giai đoạn 3 (Phase 3): Module UART 9-Byte Non-Blocking & Luồng Điều Khiển DP (Confirm-State)
- Triển khai `uart_parser.c` (Ring-Buffer 512 B, resync 4 điều kiện cho `{0x11, 0x13–0x17, 0x21}`), `uart_tx_mgr.c` (Retry 3 lần, không Heartbeat, hoàn tác UI khi fail-fast), `tuya_dp_adapter.c` (26 DP qua API TuyaOpen `TUYA_EVENT_DP_RECEIVE_OBJ/RAW` & `tuya_iot_dp_obj/raw_report`), `dp_confirm.c` (`pending_confirm_mask`) và `eco_scheduler.c` (`DP 104`) chạy cục bộ trên ESP32.

### 5. Giai đoạn 4 (Phase 4): Tối Ưu Thương Mại (RAM Shadow, Deadband/Throttling & LAN/BLE Local)
- Triển khai `dp_shadow.c` (tĩnh trên BSS cho 26 DP, bảo vệ Mutex), `dp_filter.c` (Urgent Bypass cho `0x11/0x13/0x15`, Deadband `|ΔTDS| >= 3 ppm`, Throttling `15–30s`, Batch Coalescing `dp_obj_t[]`, Inactivity Trailing Flush 30s), khóa LAN v3.5 (`tuya_lan.c`, `AES-128-GCM`) và đánh giá BLE Local Fallback *(tùy chọn trên TuyaOpen; bắt buộc bảo toàn Wi-Fi NVS & tự reconnect)*.

### 6. Giai đoạn 5 (Phase 5): Giám Sát Lỗi UART, Ngoại Tuyến, OTA ESP32 & Factory Test Mode
- *(Tạm giữ đầu mục; nội dung chi tiết Checklist, Test Cases & Gate 5 sẽ được triển khai sau khi chốt Review Phase 0–4: phát hiện mất giao tiếp UART khi Retry fail-fast bật `Bit 8`, Offline Ring-Buffer 256 KB, OTA ESP32 qua `tkl_ota` có Rollback 60s và Factory Test `RSSI >= -65 dBm` qua `tal_wifi_scan_ap`.)*

---

## IV. NGHIỆM THU CUỐI GIAI ĐOẠN CÔ LẬP & BÀN GIAO TÍCH HỢP

### 1. Ma Trận Kiểm Thử End-to-End (Stress Test, Soak Test 24h & Đo Tài Nguyên)
*(Chờ hoàn thiện sau Phase 5: đo `Min Free Heap >= 60 KB` khi chạy đồng thời Wi-Fi TLS + BLE, Stack High Watermark từng Task Core 0/Core 1, Stress Test UART 9 byte & Soak Test 24h không Crash/Coredump.)*

### 2. Hợp Đồng Giao Tiếp (Interface Contract) Bàn Giao Cho Đội Main MCU & Đội App OEM
*(Chờ hoàn thiện sau Phase 5: đóng gói bàn giao `ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md`, bảng 26 DP chuẩn `DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`, Bitmap `fault` 16-bit, quy tắc Confirm-State & Safety Override và đặc tả 6 byte Raw của `eco_schedule`.)*

### 3. Checklist Chuyển Giao Sang Giai Đoạn Tích Hợp Phần Cứng Thật & Bảo Mật Sản Xuất (Post-R&D)
*(Chờ hoàn thiện sau Phase 5: chuyển từ PC Simulator sang Main MCU thật, chuyển từ Smart Life sang OEM App, kiểm tra strapping pin `GPIO2` trên PCB, bật Secure Boot V2, Flash Encryption `AES-256-XTS`, khóa eFuse Debug, Anti-Rollback và Factory Provisioning.)*
