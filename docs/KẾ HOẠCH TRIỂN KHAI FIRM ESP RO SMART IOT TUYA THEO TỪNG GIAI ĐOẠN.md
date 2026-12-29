# KẾ HOẠCH TRIỂN KHAI FIRM ESP RO SMART IOT TUYA THEO TỪNG GIAI ĐOẠN

* **Phiên bản tài liệu:** `v2.0 — TuyaOpen + UART 9-Byte Optimized (No Heartbeat, No MCU OTA, 26 DPs)`

* **Tài liệu kiến trúc tham chiếu:** `TÓM TẮT CHI TIẾT LUỒNG LOGIC HOẠT ĐỘNG ESP RO IOT TUYA.md` *(v2.0 — Mục I & II: Kiến trúc TuyaOpen, Phân vùng 8 MB, Core 0/1 FreeRTOS & 6 Sơ đồ luồng)*

* **Đặc tả giao thức UART (Single Source of Truth):** `ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md` *(tài liệu độc lập dùng chung cho cả đội ESP32 và đội Main MCU)*

* **Phần cứng mục tiêu:** `ESPRESSIF ESP32-WROOM-32E-N8` (Dual-Core Xtensa LX6, 8 MB SPI Flash, 520 KB SRAM, Wi-Fi 2.4 GHz + BLE 4.2)

* **Nền tảng Firmware mục tiêu:** **`TuyaOpen` (Apache 2.0, `tos.py` CLI trên nền ESP-IDF)** — tự chủ build & kiểm thử thực tế không phụ thuộc thời gian duyệt tài khoản Organization cho Tuya Wind IDE *(lớp `src/tuya_bridge/` cô lập SDK giúp dễ dàng port ngược sang TuyaOS thương mại sau này nếu cần)*.

* **Môi trường phát triển cô lập:** `PC Main MCU Simulator (Python UART 9-Byte Tool)` $\leftrightarrow$ `ESP32-WROOM-32E-N8 (TuyaOpen)` $\leftrightarrow$ `Smart Life App` & `Tuya Dev Platform (Region AY — Singapore)`

* **Chuẩn giao tiếp UART đã chốt:** **Khung cố định 9 byte phân nhóm theo tần suất (`0xA0 | DIR | CMD | D0 | D1 | D2 | D3 | CHK | 0xAF`, 6 nhóm `0x11, 0x13–0x17`)** — **Không dùng Heartbeat**, **không dùng MCU Main OTA**; LED trạng thái mạng nối thẳng `GPIO2` của ESP32; lịch `eco_schedule` (`DP 104`) chạy trực tiếp trên ESP32.

* **Product ID (`PID`) tái sử dụng trên Tuya Platform:** `wni0br8molrcsjmo` *(26 DP chuẩn: `DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`; dùng kèm **TuyaOpen Dedicated License**)*.

* **4 Nguyên tắc bắt buộc:** (1) Chia để trị $\cdot$ (2) Module hóa & Zero Breaking Changes $\cdot$ (3) Thiết kế chuẩn thương mại $\cdot$ (4) Kiểm chứng theo Gate PASS (hoàn tất 100% Checklist & PASS giai đoạn hiện tại mới chuyển sang giai đoạn kế tiếp).

## 📑 Mục Lục

* [TỔNG QUAN LỘ TRÌNH & CỔNG KIỂM CHỨNG (MASTER GATE TRACKER)](#tổng-quan-lộ-trình--cổng-kiểm-chứng-master-gate-tracker)

* [GIAI ĐOẠN 0 (PHASE 0): THIẾT LẬP HẠ TẦNG TUYA DEV PLATFORM & MÔI TRƯỜNG BUILD TUYAOPEN](#giai-đoạn-0-phase-0-thiết-lập-hạ-tầng-tuya-dev-platform--môi-trường-build-tuyaopen)

  * [0.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)](#01-mục-tiêu--ranh-giới-module-zero-breaking-changes)

  * [0.2. Checklist Hạng Mục Thực Hiện Chi Tiết](#02-checklist-hạng-mục-thực-hiện-chi-tiết)

  * [0.3. Bảng Chuẩn Hóa DP Schema & Chú Thích Sử Dụng Trên Tuya Dev Platform](#03-bảng-chuẩn-hóa-dp-schema--chú-thích-sử-dụng-trên-tuya-dev-platform)

  * [0.4. Kịch Bản Kiểm Thử (Test Cases — Phase 0)](#04-kịch-bản-kiểm-thử-test-cases--phase-0)

  * [0.5. Tiêu Chí PASS (Gate 0 — Mở Khóa Giai Đoạn 1)](#05-tiêu-chí-pass-gate-0--mở-khóa-giai-đoạn-1)

* [GIAI ĐOẠN 1 (PHASE 1): DỰNG KHUNG FIRMWARE ESP32, HAL, PARTITION 8 MB, CORE 0/1 & KẾT NỐI MẠNG CƠ BẢN](#giai-đoạn-1-phase-1-dựng-khung-firmware-esp32-hal-partition-8-mb-core-01--kết-nối-mạng-cơ-bản)

  * [1.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)](#11-mục-tiêu--ranh-giới-module-zero-breaking-changes)

  * [1.2. Checklist Hạng Mục Thực Hiện Chi Tiết](#12-checklist-hạng-mục-thực-hiện-chi-tiết)

  * [1.3. Kịch Bản Kiểm Thử (Test Cases — Phase 1)](#13-kịch-bản-kiểm-thử-test-cases--phase-1)

  * [1.4. Tiêu Chí PASS (Gate 1 — Mở Khóa Giai Đoạn 2)](#14-tiêu-chí-pass-gate-1--mở-khóa-giai-đoạn-2)

* [GIAI ĐOẠN 2 (PHASE 2): CHUẨN HÓA UART 9 BYTE & XÂY DỰNG PC MAIN MCU SIMULATOR (ĐỘC LẬP)](#giai-đoạn-2-phase-2-chuẩn-hóa-uart-9-byte--xây-dựng-pc-main-mcu-simulator-độc-lập)

  * [2.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)](#21-mục-tiêu--ranh-giới-module-zero-breaking-changes)

  * [2.2. Tham Chiếu Đặc Tả Giao Thức UART Cố Định 9 Byte (Tách File Độc Lập)](#22-tham-chiếu-đặc-tả-giao-thức-uart-cố-định-9-byte-tách-file-độc-lập)

  * [2.3. Kiến Trúc Module Nội Bộ Của PC Main MCU Simulator](#23-kiến-trúc-module-nội-bộ-của-pc-main-mcu-simulator)

  * [2.4. Checklist Hạng Mục Thực Hiện Chi Tiết](#24-checklist-hạng-mục-thực-hiện-chi-tiết)

  * [2.5. Kịch Bản Kiểm Thử (Test Cases — Phase 2)](#25-kịch-bản-kiểm-thử-test-cases--phase-2)

  * [2.6. Tiêu Chí PASS (Gate 2 — Mở Khóa Giai Đoạn 3)](#26-tiêu-chí-pass-gate-2--mở-khóa-giai-đoạn-3)

* [GIAI ĐOẠN 3 (PHASE 3): MODULE UART 9-BYTE NON-BLOCKING & LUỒNG ĐIỀU KHIỂN DP (CONFIRM-STATE)](#giai-đoạn-3-phase-3-module-uart-9-byte-non-blocking--luồng-điều-khiển-dp-confirm-state)

  * [3.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)](#31-mục-tiêu--ranh-giới-module-zero-breaking-changes)

  * [3.2. Checklist Hạng Mục Thực Hiện Chi Tiết](#32-checklist-hạng-mục-thực-hiện-chi-tiết)

  * [3.3. Kịch Bản Kiểm Thử (Test Cases — Phase 3)](#33-kịch-bản-kiểm-thử-test-cases--phase-3)

  * [3.4. Tiêu Chí PASS (Gate 3 — Mở Khóa Giai Đoạn 4)](#34-tiêu-chí-pass-gate-3--mở-khóa-giai-đoạn-4)

* [GIAI ĐOẠN 4 (PHASE 4): TỐI ƯU THƯƠNG MẠI (RAM SHADOW, DEADBAND/THROTTLING & LAN/BLE LOCAL)](#giai-đoạn-4-phase-4-tối-ưu-thương-mại-ram-shadow-deadbandthrottling--lanble-local)

  * [4.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)](#41-mục-tiêu--ranh-giới-module-zero-breaking-changes)

  * [4.2. Ma Trận Chính Sách Lọc Dữ Liệu (Deadband, Throttling & Urgent Bypass)](#42-ma-trận-chính-sách-lọc-dữ-liệu-deadband-throttling--urgent-bypass)

  * [4.3. Checklist Hạng Mục Thực Hiện Chi Tiết](#43-checklist-hạng-mục-thực-hiện-chi-tiết)

  * [4.4. Kịch Bản Kiểm Thử (Test Cases — Phase 4)](#44-kịch-bản-kiểm-thử-test-cases--phase-4)

  * [4.5. Tiêu Chí PASS (Gate 4 — Mở Khóa Giai Đoạn 5)](#45-tiêu-chí-pass-gate-4--mở-khóa-giai-đoạn-5)

* [GIAI ĐOẠN 5 (PHASE 5): GIÁM SÁT LỖI UART, NGOẠI TUYẾN, OTA ESP32 & FACTORY TEST MODE](#giai-đoạn-5-phase-5-giám-sát-lỗi-uart-ngoại-tuyến-ota-esp32--factory-test-mode)

* [NGHIỆM THU CUỐI GIAI ĐOẠN CÔ LẬP & BÀN GIAO TÍCH HỢP](#nghiệm-thu-cuối-giai-đoạn-cô-lập--bàn-giao-tích-hợp)

## TỔNG QUAN LỘ TRÌNH & CỔNG KIỂM CHỨNG (MASTER GATE TRACKER)

| Giai đoạn | Trọng tâm triển khai | Đầu ra chính (Deliverable) | Trạng thái tài liệu | 
| ----- | ----- | ----- | ----- | 
| **Phase 0** | Hạ tầng Tuya Dev Platform, DP Schema, TuyaOpen License & TuyaOpen Toolchain (`tos.py`) | Tái sử dụng `PID` (`wni0br8molrcsjmo`), **26 DP chuẩn** (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`), **TuyaOpen Dedicated License** (`UUID`/`AuthKey`), Virtual Device OK, Build/Flash `switch_demo` OK trên `ESP32-WROOM-32E-N8` | **✅ Đã PASS Gate 0 (25/12/2026)** | 
| **Phase 1** | **Firmware ESP32** — Khung Dự Án TuyaOpen, HAL, Partition 8 MB (8 phân vùng), Core 0/1 & Kết Nối Mạng Cơ Bản | Firmware khung TuyaOpen (`CMakeLists.txt`, `tos.py`) chạy ổn định, **bỏ phân vùng `mcu_ota`**, ghép nối Smart Life (BLE/AP), tắt EZ Mode, LED `GPIO2` trực tiếp trên ESP32, nút `GPIO0` 5s & đồng bộ giờ `tal_time` *(chưa cần Simulator)* | **✅ Đã PASS Gate 1 (23/12/2026)** | 
| **Phase 2** | **Chuẩn hóa UART 9 Byte & PC Main MCU Simulator** (Python + USB-TTL 3.3V) | Đặc tả UART 9 byte (`0xA0...0xAF`, **6 nhóm trạng thái, bỏ Heartbeat**) + Tool Simulator hỗ trợ 4 mức nhiệt/lưu lượng nóng nhanh, Safety Override & Fault Injection *(đã bổ sung thêm nút `Inject UART Noise` 25/12/2026)* | **✅ Đã PASS Gate 2 (giữ nguyên)** | 
| **Phase 3** | **Firmware ESP32** — UART 9-Byte Non-Blocking & Luồng Điều Khiển DP (Confirm-State) | Parser 9 byte cố định (không Heartbeat), Retry `0x12`, ánh xạ 26 DP qua API TuyaOpen (`tuya_iot_dp_obj_report` / `raw_report`), Confirm-State chống trạng thái giả & `eco_schedule` chạy cục bộ trên ESP32 | **✅ Đã PASS Gate 3 (25/12/2026)** | 
| **Phase 4** | **Firmware ESP32** — Tối Ưu Thương Mại (RAM Shadow, Deadband/Throttling & LAN v3.5 / BLE Local) | RAM Device Shadow 26 DP (Mutex), bộ lọc Deadband/Throttling (`TDS`, `water_total`) + Urgent Bypass + Batch `dp_obj_t[]`, LAN v3.5 (`< 50 ms`) & BLE Local DP (`ENABLE_BT_CTRL=1`) + tự phục hồi Wi-Fi NVS | **✅ Đã PASS Gate 4 (29/12/2026)** | 
| **Phase 5** | **Firmware ESP32** — Giám Sát Lỗi UART (Retry Fail), Offline Ring-Buffer, OTA ESP32 (`tkl_ota`) & Factory Test | Phát hiện mất UART khi Retry fail (`Bit 8`), đồng bộ bù ngoại tuyến, OTA ESP32 có Rollback 60s *(không MCU OTA)* & Factory Test `RSSI` (`tal_wifi_scan_ap`) | ⏳ Chờ triển khai chi tiết | 

## GIAI ĐOẠN 0 (PHASE 0): THIẾT LẬP HẠ TẦNG TUYA DEV PLATFORM & MÔI TRƯỜNG BUILD TUYAOPEN

### 0.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)

* **Mục tiêu cốt lõi:** Tái sử dụng `Product ID (PID: wni0br8molrcsjmo)` và bộ **26 DP chuẩn** trên **Tuya Dev Platform (`platform.tuya.com` / `iot.tuya.com` — Region AY Singapore)**, cấp phát **TuyaOpen Dedicated License (`UUID`/`AuthKey`)** và xác nhận chuỗi công cụ **TuyaOpen (`tos.py`)** (**Build** $\rightarrow$ **Flash** $\rightarrow$ **Boot** $\rightarrow$ **Connect Cloud**) hoạt động sạch 100% trên kit phần cứng thật **`ESP32-WROOM-32E-N8`** mà không cần chờ duyệt tài khoản Organization.

* **Ranh giới thực hiện (Strict Scope):**

  * **Làm trong Phase 0:** Khóa 100% **26 DP Schema (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`)** trên `PID: wni0br8molrcsjmo`, kiểm thử hiển thị bằng Virtual Device trên Smart Life App, nhận **TuyaOpen Dedicated License (`UUID`/`AuthKey`)**, dựng môi trường **`TuyaOpen` (`tos.py` CLI + ESP-IDF)** cho ESP32 (8 MB Flash), kiểm tra phần cứng kit ESP32 + USB-to-TTL 3.3V và chạy thông demo **`apps/tuya_cloud/switch_demo`** của TuyaOpen lên Cloud.

  * **Không làm trong Phase 0:** Chưa viết module `uart_proto`, `dp_engine`, `offline_buffer` trong `firmware_esp32/`. Mọi logic firmware sản phẩm chỉ bắt đầu sau khi Gate 0 đạt **PASS 100%**.

### 0.2. Checklist Hạng Mục Thực Hiện Chi Tiết

#### A. Khởi tạo Product & DP Schema trên `platform.tuya.com` (Product Development)

* \[x\] **0.A.1.** Đăng nhập tài khoản `platform.tuya.com`, vào **Product** $\rightarrow$ **Development** $\rightarrow$ **Create**.

* \[x\] **0.A.2.** Chọn đúng danh mục: **Kitchen Appliances** $\rightarrow$ **Water Purifier** *(trên giao diện `platform.tuya.com`, tìm nhanh qua ô `Find product solutions`)*, giao thức **Wi-Fi + Bluetooth (BLE)** *(đã khởi tạo trước đó trên tài khoản dev và tái sử dụng nguyên trạng sang luồng TuyaOpen)*.

* \[x\] **0.A.3.** Ghi nhận & **tái sử dụng** **`Product ID (PID)`** đã tạo vào cấu hình dự án (`PID: wni0br8molrcsjmo` — giữ nguyên `PID` và 26 DP trong suốt quá trình phát triển với TuyaOpen).

* \[x\] **0.A.4.** Khai báo đầy đủ toàn bộ **bảng 26 DP chuẩn (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`)** theo đúng mục **0.3** bên dưới.

* \[x\] **0.A.5.** Vào mục **Device Interaction** $\rightarrow$ **Panel Control**, chọn một **All-in-One Panel** (`Water Purifier-L Classic` + `Debug Panel` kiểm thử đủ 26 DP trên Cloud/App), đồng thời vào **Product Configuration** $\rightarrow$ **Multilingual** $\rightarrow$ **Data Point** điền đầy đủ tên **`English`** + **`Simplified Chinese`** cho toàn bộ **Custom Functions (`DP 101, 102, 104, 105–112`)** để App không tự ẩn các DP mở rộng.

* \[x\] **0.A.6.** Kiểm tra trước giao diện & định dạng dữ liệu bằng **Virtual Device** (quét mã QR từ Smart Life App, `TC-0.1` PASS).

#### B. Cấp phát TuyaOpen Dedicated License & Quản trị Bảo mật Khóa

> \[!WARNING\]
> **Bắt buộc lưu ý:** **TuyaOpen sử dụng loại License riêng (`TuyaOpen Dedicated License`: `UUID` 20 ký tự + `AuthKey` 32 ký tự) — KHÔNG dùng chung với License TuyaOS thông thường.**

* \[x\] **0.B.1.** Vào mục **Hardware Development** của Product `wni0br8molrcsjmo`, xác nhận cấu hình **Custom Firmware (`firm_ro_purifier_esp32`, `Firmware key: keyh4r7ygnjjpnq5`, `v1.0.0`, thay thế key cũ `keyvrfpse3hm8xqh`)** gắn trên nhánh Hardware `WBR3` để mở khóa nhận TuyaOpen License.

* \[x\] **0.B.2.** Nhận **TuyaOpen Dedicated License (`UUID` 20 ký tự + `AuthKey` 32 ký tự — Order `LJ2612231768039S`)** gắn với `PID: wni0br8molrcsjmo` trên `platform.tuya.com` và nạp trực tiếp vào Flash KV của kit qua serial CLI (`auth` / `auth-read`, **không lưu vào Git**).

* \[x\] **0.B.3.** Thiết lập `.gitignore` chặn `secrets_local.h`, `tuya_config_local.h`, `*.key`, `*license*` — **cấm tuyệt đối commit `UUID`, `AuthKey` hoặc mật khẩu Wi-Fi lên Git**. Chuẩn bị sẵn phương án nạp License bằng **`tyutool`** (`tyutool authorize --uuid <UUID> --authkey <AUTHKEY>`) hoặc lệnh serial `auth <uuid> <authkey>` (hoặc qua file cục bộ `secrets_local.h` bị `.gitignore` chặn khi debug).

#### C. Thiết lập Tài khoản Test Smart Life & Đồng bộ Vùng Singapore (`Region AY`)

* \[x\] **0.C.1.** Cài đặt **Smart Life App** (tài khoản đăng ký quốc gia **Việt Nam +84** để tự định tuyến về **Singapore `Region AY`**).

* \[x\] **0.C.2.** Kiểm tra quyền truy cập **Product** $\rightarrow$ **Device Logs** (`Log query`) và **Device Debugging** trên `platform.tuya.com` *(đã kiểm chứng thực tế truy vấn log và gửi `DP 104` thành công)*.

* \[x\] **0.C.3.** Chuẩn bị mạng **Wi-Fi 2.4 GHz** ổn định (`SHT` / Hotspot `Redmi Note 13` 2.4 GHz — có quyền tắt WAN/4G để test LAN v3.5 ở Phase 4).

#### D. Dựng Môi Trường Build TuyaOpen (`tos.py`) & Kiểm Tra Phần Cứng `ESP32-WROOM-32E-N8`

* \[x\] **0.D.1.** Cài đặt công cụ nền trên **Ubuntu Linux / WSL2** (`git`, `python3`, `python3-pip`, `python3-venv`, `cmake`, `ninja-build`, `libusb-1.0-0`, `lcov`) kết hợp VS Code *(không cần cài Tuya Wind IDE và không chờ duyệt quyền Organization)*.

* \[x\] **0.D.2.** Clone mã nguồn mở **`TuyaOpen`** (`git clone https://github.com/tuya/TuyaOpen.git`), khởi tạo môi trường (`. ./export.sh`) và kiểm tra bằng `tos.py version` & `tos.py check` *(tự động tải toolchain ESP-IDF và lớp porting `TuyaOpen-esp32`)*.

* \[x\] **0.D.3.** Chọn target **`ESP32.config`** qua `tos.py config choice`, xác minh cấu hình Flash size = **8 MB**, `UART0` (`115200`/`460800 bps`), chip `ESP32-D0WD-V3` (`ESP32 rev v3.1`, `8MB DIO`) qua `sdkconfig.defaults` & boot log thực tế.

* \[x\] **0.D.4.** Hardware Sanity Check: xác nhận kit `ESP32-WROOM-32E-N8` báo đúng **8 MB Flash**, nhận đủ 2 cổng COM riêng (`COM5` CP210x `UART0` + `COM9` CH340 USB-to-TTL `3.3V` cho `UART2` chạy thông `115200 bps`).

* \[x\] **0.D.5.** Biên dịch demo chuẩn **`apps/tuya_cloud/switch_demo`** của TuyaOpen bằng `tos.py build` đạt **0 Error** *(đã nâng `tuya_app_main` stack lên `10 KB` để tránh `ESP_RST_PANIC` khi bắt tay mbedTLS)*, nạp vào kit (`COM7`) với `PID: wni0br8molrcsjmo` + `UUID`/`AuthKey` TuyaOpen (lưu trong Flash KV), ghép nối BLE thành công với Smart Life App, đồng bộ đủ 26 DP Schema, `TUYA_EVENT_MQTT_CONNECTED` (`m1-sg.iotbing.com:8883`, `Region SG/AY`), LAN v3.5 active và `Free Heap = 70.4 KB` ổn định.

### 0.3. Bảng Chuẩn Hóa DP Schema & Chú Thích Sử Dụng Trên Tuya Dev Platform

> \[!IMPORTANT\]
> Bảng dưới đây là **nguồn sự thật duy nhất (Single Source of Truth)** cho Tuya Dev Platform (`PID: wni0br8molrcsjmo`), Firmware ESP32 và PC Main MCU Simulator (**26 DP thực tế: `DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`**). Các Standard DP ID (`1..6, 9, 15, 17..21, 23, 30, 101`) giữ nguyên ID cố định của danh mục **Water Purifier** trên `platform.tuya.com`; **không** ánh xạ Tuya DP ID lên khung UART 9 byte (`tuya_dp_adapter.c` chuyển đổi nội bộ sang 6 nhóm `0x11, 0x13–0x17`).

| DP ID | Tên hiển thị / Nghĩa | Identifier (`DP Code`) | Kiểu Tuya Platform | Quyền | Cấu hình Dải giá trị / Scale / Step / Chi tiết | 
| :---: | :--- | :--- | :--- | :---: | :--- | 
| `1` | `tds_out` *(Required)* | `tds_out` | Value (Integer) | `RO` | `Min: 0`, `Max: 1000`, `Pitch: 1`, `Scale: 0`, Unit: `ppm` | 
| `2` | `tds_in` | `tds_in` | Value (Integer) | `RO` | `Min: 0`, `Max: 2000`, `Pitch: 1`, `Scale: 0` *(ppm)* | 
| `3` | `filter_life_1` *(Sơ cấp)* | `pp_filtertime` | Value (Integer) | `RO` | Tuổi thọ còn lại **Tầng lõi 1 — Sơ cấp** (`0–100`, Pitch `1`, `%`) | 
| `4` | `filter_life_3` *(Chức năng)* | `cto_filtertime` | Value (Integer) | `RO` | Tuổi thọ còn lại **Tầng lõi 3 — Chức năng** (`0–100`, Pitch `1`, `%`) *(chú ý DP 4 = Lõi 3)* | 
| `5` | `filter_life_2` *(Lõi RO)* | `ro_filtertime` | Value (Integer) | `RO` | Tuổi thọ còn lại **Tầng lõi 2 — RO** (`0–100`, Pitch `1`, `%`) *(chú ý DP 5 = Lõi 2)* | 
| `6` | `filter_life_4` *(Tạo khoáng)* | `cbpa_filtertime` | Value (Integer) | `RO` | Tuổi thọ còn lại **Tầng lõi 4 — Tạo khoáng TDS** (`0–100`, Pitch `1`, `%`) | 
| `9` | `water_total` | `water_total` | Value (Integer) | `RO` | Tổng lượng nước tinh khiết đã lọc tích lũy: `0–65535`, Pitch `1`, Scale `0`, Unit: `L` | 
| `15` | `child_lock` | `child_lock` | Bool | `RW` | Khóa an toàn trẻ em cho vòi nước nóng | 
| `17` | `reset_filter_2` *(Lõi RO)* | `ro_filter_reset` | Bool | `RW` | Lệnh reset **Tầng lõi 2 — RO** (`true` $\rightarrow$ UART `D1=0x02`) | 
| `18` | `reset_filter_3` *(Chức năng)* | `cto_filter_reset` | Bool | `RW` | Lệnh reset **Tầng lõi 3 — Chức năng** (`true` $\rightarrow$ UART `D1=0x03`) | 
| `19` | `reset_filter_1` *(Sơ cấp)* | `pp_filter_reset` | Bool | `RW` | Lệnh reset **Tầng lõi 1 — Sơ cấp** (`true` $\rightarrow$ UART `D1=0x01`) | 
| `20` | `reset_filter_4` *(Tạo khoáng)* | `cbpa_filter_reset` | Bool | `RW` | Lệnh reset **Tầng lõi 4 — Tạo khoáng** (`true` $\rightarrow$ UART `D1=0x04`) | 
| `21` | `switch_cold` | `switch` | Bool | `RW` | Bật/tắt hệ thống làm lạnh nước | 
| `23` | `fault` | `fault` | **Fault (Bitmap)** | `RO` | **Nhãn lỗi theo đúng thứ tự Bit 0 $\rightarrow$ Bit 8 (UART 16-bit):** `Bit 0: e0_board_comm`, `Bit 1: e1_water_overflow`, `Bit 2: e2_low_flow`, `Bit 3: e3_temp_sensor`, `Bit 4: e4_no_heating`, `Bit 5: e5_overheat_steam`, `Bit 6: e6_electro_short`, `Bit 7: e7_electro_open`, `Bit 8: mcu_comm_lost` | 
| `30` | `wash` | `auto_clean` | Bool | `RW` | Kích hoạt chu trình tự động sục rửa màng RO (Auto-Flush) | 
| `101` | `switch_hot` | `switch_1` | Bool | `RW` | Bật/tắt hệ thống gia nhiệt nước nóng | 
| `102` | `ph_power_level` | `ph_power_level` | Value (Integer) | **`RW`** | Cài đặt **cấp công suất điện phân pH** (`level 1..6`): `1–6`, `Pitch: 1`, `Scale: 0`, **mặc định: `4`** | 
| `104` | `eco_schedule` | `eco_schedule` | **Raw** | `RW` | Mảng 6 byte nhị phân cấu hình lịch tắt nóng/lạnh ban đêm (**lưu & tự chạy trực tiếp trên ESP32** theo đồng hồ TuyaOpen `tal_time`, đến giờ tự gửi lệnh `0x12` xuống Main MCU) | 
| `105` | `temp_level_1` | `temp_level_1` | Value (Integer) | **`RW`** | Mức nhiệt độ làm nóng nhanh **Cấp 1**: `40–95`, **`Pitch: 5`**, `Scale: 0`, Unit: `°C` *(mặc định: `45°C`)* | 
| `106` | `temp_level_2` | `temp_level_2` | Value (Integer) | **`RW`** | Mức nhiệt độ làm nóng nhanh **Cấp 2**: `40–95`, **`Pitch: 5`**, `Scale: 0`, Unit: `°C` *(mặc định: `55°C`)* | 
| `107` | `temp_level_3` | `temp_level_3` | Value (Integer) | **`RW`** | Mức nhiệt độ làm nóng nhanh **Cấp 3**: `40–95`, **`Pitch: 5`**, `Scale: 0`, Unit: `°C` *(mặc định: `75°C`)* | 
| `108` | `temp_level_4` | `temp_level_4` | Value (Integer) | **`RW`** | Mức nhiệt độ làm nóng nhanh **Cấp 4**: `40–95`, **`Pitch: 5`**, `Scale: 0`, Unit: `°C` *(mặc định: `95°C`)* | 
| `109` | `volume_level_1` | `volume_level_1` | Value (Integer) | **`RW`** | Mức lưu lượng/dung tích nóng nhanh **Cấp 1**: `150–1000`, **`Pitch: 50`**, `Scale: 0`, Unit: `mL` *(mặc định: `150 mL`)* | 
| `110` | `volume_level_2` | `volume_level_2` | Value (Integer) | **`RW`** | Mức lưu lượng/dung tích nóng nhanh **Cấp 2**: `150–1000`, **`Pitch: 50`**, `Scale: 0`, Unit: `mL` *(mặc định: `250 mL`)* | 
| `111` | `volume_level_3` | `volume_level_3` | Value (Integer) | **`RW`** | Mức lưu lượng/dung tích nóng nhanh **Cấp 3**: `150–1000`, **`Pitch: 50`**, `Scale: 0`, Unit: `mL` *(mặc định: `500 mL`)* | 
| `112` | `volume_level_4` | `volume_level_4` | Value (Integer) | **`RW`** | Mức lưu lượng/dung tích nóng nhanh **Cấp 4**: `150–1000`, **`Pitch: 50`**, `Scale: 0`, Unit: `mL` *(mặc định: `1000 mL`)* | 

#### Chú thích ý nghĩa & quy ước sử dụng các DP quan trọng (Reference Notes)

1. **Không có DP nguồn tổng (`switch` nguồn):** Máy lọc nước RO cấp nguồn liên tục 24/24; trên chuẩn Tuya Water Purifier, `DP 21` (`switch`) được dùng làm công tắc làm lạnh (`switch_cold`) và `DP 101` (`switch_1`) làm công tắc nước nóng (`switch_hot`), bên cạnh `DP 15` (`child_lock`) và `DP 30` (`auto_clean` / `wash`).

2. **Cách dùng `ph_power_level` (`DP 102`):** Cài đặt (`RW`) **cấp độ công suất điện phân pH** từ **Level `1` $\rightarrow$ Level `6`**, **mặc định = `4`**. Dùng kiểu `Value (Integer)` (`1–6`, `Pitch: 1`) để truyền thẳng `0x01..0x06` trên 1 byte UART (`0x11` & `0x12`), không lệch chỉ số.

3. **Ý nghĩa của `water_total` (`DP 9`):** Tổng lượng nước tinh khiết đã lọc tích lũy (Lít), dùng để tính tuổi thọ lõi lọc theo lưu lượng thực tế, vẽ biểu đồ tiêu thụ trên App và phục vụ bảo hành/CRM. *(Lưu ý: `uint16` tối đa `65535 L` phù hợp quy mô gia đình ~10–15 năm; khi đạt `65535` giữ bão hòa — saturate, không tràn vòng về `0`.)*

4. **Bộ cài đặt 4 mức nhiệt độ (`DP 105–108`) & 4 mức lưu lượng (`DP 109–112`) cho module làm nóng nhanh:**
   * Tách thành 8 Custom DP kiểu `Value (Integer)` (`105..112`) để tương thích ngay với thanh trượt/stepper của **Smart Life All-in-One Panel** & Virtual Device mà không cần viết panel tùy biến phức tạp.
   * **4 mức nhiệt độ (`DP 105–108`):** Cho phép tùy chỉnh trên App trong dải **`40–95°C`**, bước nhảy tối thiểu **`5°C`** (mặc định `45 / 55 / 75 / 95 °C`). Truyền trực tiếp 4 byte nguyên (`40..95`) trong đúng **1 khung 9 byte `0x13`**.
   * **4 mức lưu lượng (`DP 109–112`):** Cho phép tùy chỉnh trên App trong dải **`150–1000 mL`**, bước nhảy tối thiểu **`50 mL`** (mặc định `150 / 250 / 500 / 1000 mL`). Trên khung UART 9 byte (`0x15` & `0x12 D0=0x08`) **mã hóa theo đơn vị `× 10 mL` (`val_uart = mL / 10` $\rightarrow$ `15..100`, bước `5`)**, vừa khít 1 byte/mức để đóng cả 4 mức vào **1 khung 9 byte `0x15` duy nhất** và không mất độ chính xác.

5. **Quy hoạch 4 tầng lõi lọc (`DP 3/5/4/6` & 4 nút reset `DP 19/17/18/20`):** Gồm (1) Sơ cấp (`DP 3 pp_filtertime` $\leftrightarrow$ `DP 19 pp_filter_reset`), (2) RO (`DP 5 ro_filtertime` $\leftrightarrow$ `DP 17 ro_filter_reset`), (3) Chức năng (`DP 4 cto_filtertime` $\leftrightarrow$ `DP 18 cto_filter_reset`), (4) Tạo khoáng TDS (`DP 6 cbpa_filtertime` $\leftrightarrow$ `DP 20 cbpa_filter_reset`). **Lưu ý thứ tự `DP 19 -> Lõi 1`, `DP 17 -> Lõi 2`, `DP 18 -> Lõi 3`, `DP 20 -> Lõi 4`** khi ánh xạ xuống `0x12 (D0=0x07, D1=1..4)`; khi nhận `0x16` xác nhận `100%`, ESP32 trả lại `false` cho DP reset tương ứng.

6. **Tại sao `fault` (`DP 23`) bắt buộc là `Bitmap`:** Mỗi bit là 1 cờ lỗi độc lập giúp hiển thị đồng thời nhiều lỗi mà không ghi đè nhau. Khung UART 9 byte dành sẵn **2 byte (`uint16`)** cho `fault`: `Bit 0..7` ánh xạ trực tiếp 1-1 với **8 mã lỗi phần cứng `E0..E7`** trong tài liệu vận hành thiết bị; riêng **`Bit 8 (mcu_comm_lost = 0x0100)`** được ESP32 tự bật khi gửi lệnh `0x12` hoặc `0x22 (D0=0x00)` bị quá 3 lần Retry (fail-fast) và tự xóa khi nhận lại khung hợp lệ từ Main MCU *(vì đã bỏ chế độ Heartbeat)*.

7. **Cấu trúc mảng 6 byte của `eco_schedule` (`DP 104` — Raw):** `[Byte 0: Enable (0/1)] [Byte 1: Start_Hour (0–23)] [Byte 2: Start_Min (0–59)] [Byte 3: End_Hour (0–23)] [Byte 4: End_Min (0–59)] [Byte 5: Days_Mask (Bit 0=T2 .. Bit 6=CN)]`. Ví dụ tắt nóng từ `22:30`–`06:00` cả tuần: `01 16 1E 06 00 7F`. **ESP32 tự lưu vào NVS và tự thực thi theo đồng hồ nội bộ TuyaOpen (`tal_time`)**, chỉ bắn lệnh 9 byte `0x12` tắt/bật nóng lạnh xuống Main MCU khi đến giờ.

8. **Lưu ý cấu hình Tuya Platform & App để hiển thị đủ 26 DP (Kinh nghiệm thực tế đã kiểm chứng 25/12/2026):**
   * **Triệu chứng từng gặp:** Firmware ESP32 đẩy đủ 26 DP lên Cloud OK nhưng **App Smart Life chỉ hiển thị các Standard Functions** (`tds_in`, `tds_out`, `filter_life`, `child_lock`, `switch_cold`, `wash`), còn toàn bộ **Custom Functions (`DP 101, 102, 104, 105–112`)** bị ẩn hoặc mất hẳn mục Settings; hoặc nút `child_lock` (`DP 15`) trên App không đổi trạng thái hiển thị / Cloud Log hiện nhãn `"Child Lock"` thay vì `ON`/`OFF`.
   * **Nguyên nhân gốc:** Trên Tuya Developer Platform, mục **Product Configuration $\rightarrow$ Multilingual $\rightarrow$ Data Point** của các Custom Functions bị **để trống cột `English` và `Simplified Chinese`** (nên App/Panel bỏ qua không render), hoặc nhãn giá trị `true`/`false` của `DP 15` bị gán chuỗi trùng nhau, cộng thêm cơ chế **cache schema Panel** rất gắt của App Smart Life.
   * **Cách khắc phục chuẩn (Bắt buộc làm mỗi khi tạo PID mới hoặc thêm Custom DP):**
     1. Vào **Tuya Developer Platform $\rightarrow$ Product $\rightarrow$ Product Configuration $\rightarrow$ Multilingual $\rightarrow$ tab `Data Point`**: bấm `Edit` (hoặc `Bulk AI Translation`) điền đầy đủ tên hiển thị ở cả hai cột **`English`** và **`Simplified Chinese`** cho toàn bộ **26 DP** (đặc biệt là `DP 101, 102, 104, 105–112`, nhãn `ON`/`OFF` của `DP 15 child_lock` và đơn vị nếu có); kiểm tra kèm tab **`Device Panel`** bên cạnh để không sót chuỗi trống.
     2. Trên điện thoại: vào App Smart Life $\rightarrow$ **Me $\rightarrow$ Settings $\rightarrow$ Clear Cache**, đóng hẳn App rồi mở lại $\rightarrow$ App tải lại schema mới và hiển thị đầy đủ **26 DP** đồng bộ 2 chiều với ESP32.
   * **Lưu ý phụ khi tra `Device log list` sau `0x21` Reset Wi-Fi:** Mỗi lần thiết bị Unbind/Reset Wi-Fi (`GATEWAY_DELETE`) rồi ghép nối lại, Tuya Cloud cấp phát một **`devId` mới** — cần lấy đúng `devid` mới trong log boot ESP32 (`[RO_USER | NET] Kich hoat Cloud thanh cong (devid=...)`) để tra trên **Log query**.

### 0.4. Kịch Bản Kiểm Thử (Test Cases — Phase 0)

| Mã Test | Hạng mục kiểm thử | Các bước thực hiện | Kết quả kỳ vọng | 
| ----- | ----- | ----- | ----- | 
| **`TC-0.1`** | **Xác minh 26 DP Schema trên Virtual Device** | Mở Virtual Device trên `platform.tuya.com`, quét QR vào Smart Life App; thử chỉnh `ph_power_level = 4..6`, `temp_level_1..4 = 45/55/75/95` (bước `5`), `volume_level_1..4 = 150/250/500/1000` (bước `50`), bấm nút `Reset` trên lõi lọc (`DP 17..20`) và bơm `tds_out = 18`, `water_total = 125`, `DP 3..6`, `fault = 0x05` (`E0 + E2`), `eco_schedule = 01161E06007F`. | App & Communication journal hiển thị đúng `ph_power_level` (`1..6`), 4 mức nhiệt (`40–95°C`, bước `5`), 4 mức lưu lượng (`150–1000 mL`, bước `50`), nút `Reset` phát đúng `DP 17..20`, `TDS = 18 ppm`, `125 L`, đủ 4 tầng lõi và báo đồng thời 2 lỗi (`E0` + `E2`) không đè nhau. | 
| **`TC-0.2`** | **Xác minh phần cứng & Build/Flash TuyaOpen** | Chạy `esptool.py flash_id`, build demo `apps/tuya_cloud/switch_demo` bằng `tos.py build` và nạp qua `UART0` (`tos.py flash`). | Nhận đúng **8 MB Flash** (`ESP32-D0WD-V3`), build **0 Error**, boot sạch không Crash/Brownout. | 
| **`TC-0.3`** | **Xác minh TuyaOpen License & Cloud Region AY** | Nạp `PID` (`wni0br8molrcsjmo`) + **TuyaOpen Dedicated License (`UUID`, `AuthKey`)** vào demo `switch_demo`, ghép nối Smart Life App qua BLE. | Tự bật pop-up BLE, ghép nối `< 30s`, báo **Online** trên `platform.tuya.com` (`Region AY`). | 
| **`TC-0.4`** | **Kiểm tra an toàn phần cứng & Git Hygiene** | Đo áp TX/RX mạch USB-to-TTL rời; kiểm tra `git status`. | Mức logic đạt **3.3V**; nhận đủ 2 cổng COM riêng; `.gitignore` chặn lộ `UUID`/`AuthKey`. | 

### 0.5. Tiêu Chí PASS (Gate 0 — Mở Khóa Giai Đoạn 1)

| \# | Tiêu chí PASS (Gate 0) | Trạng thái | 
| ----- | ----- | ----- | 
| 1 | Product Water Purifier tái sử dụng **`PID` cố định (`wni0br8molrcsjmo`)** và khai báo đủ **26 DP chuẩn (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`)**. | `[x]` | 
| 2 | `TC-0.1` **PASS**: Virtual Device hiển thị đúng `ph_power_level` (`1..6`, mặc định `4`), 4 mức nhiệt nóng nhanh (`40–95°C`, bước `5`), 4 mức lưu lượng (`150–1000 mL`, bước `50`), 4 tầng lõi, `water_total`, `eco_schedule` và nhiều bit lỗi đồng thời. | `[x]` | 
| 3 | `TC-0.2` & `TC-0.3` **PASS**: Build TuyaOpen (`tos.py`) **0 Error**, nạp chạy ổn định trên `ESP32-WROOM-32E-N8` (8 MB) với **TuyaOpen Dedicated License**, ghép nối BLE thành công và Online trên `Region AY` (`devId: a32cbf627c205e5fceu20n`, `m1-sg.iotbing.com:8883`, `Free Heap ~70 KB`). | `[x]` | 
| 4 | `TC-0.4` **PASS**: Đủ 2 cổng COM (`COM5` `UART0` + `COM9` USB-to-TTL 3.3V cho `UART2`) và `.gitignore` khóa chặn lộ License (`secrets_local.h`, `tuya_config_local.h`, `*.key`, `*license*`). | `[x]` | 

## GIAI ĐOẠN 1 (PHASE 1): DỰNG KHUNG FIRMWARE ESP32, HAL, PARTITION 8 MB, CORE 0/1 & KẾT NỐI MẠNG CƠ BẢN

### 1.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)

* **Mục tiêu cốt lõi:** Khởi tạo bộ khung firmware chuẩn thương mại trên **`ESP32-WROOM-32E-N8` (`TuyaOpen` — `tos.py` + ESP-IDF)**, kích hoạt bảng phân vùng Flash **8 MB**, lớp **`hal/`** (LED trạng thái mạng nối trực tiếp `GPIO2` của ESP32, nút Reset Wi-Fi `GPIO0`, driver `UART2`), kiến trúc phân luồng **Core 0 / Core 1 FreeRTOS**, và hoàn thiện kết nối mạng **BLE Auto-Discovery + AP Mode (tắt cứng EZ Mode) + Cloud Singapore (`Region AY`) + đồng bộ giờ UTC+7 (`tal_time`)** — hoàn toàn **chưa cần PC Main MCU Simulator**.

* **Ranh giới thực hiện (Strict Scope):**

  * **Làm trong Phase 1:** Tạo cấu trúc `firmware_esp32/` (kèm file build TuyaOpen `CMakeLists.txt`, `app_default.config` / `config/ESP32_8MB.config`, `tuya_config.h`), `partitions_8mb.csv`, `sdkconfig.defaults`, `include/app_config.h`, `include/dp_schema.h`, `src/main/tuya_app_main.c`, `src/hal/` (`hal_board`, `hal_uart`), `src/tuya_bridge/` (`tuya_net_mgr`, `tuya_time_sync`) và `task_sys_monitor` trên Core 1.

  * **Không làm trong Phase 1:** Các module `uart_proto/`, `dp_engine/`, `reliability/`, `factory_test/` chỉ tạo header stub giữ ranh giới, chưa viết logic giao tiếp UART/DP.

### 1.2. Checklist Hạng Mục Thực Hiện Chi Tiết

#### A. Khởi Tạo Cấu Trúc Dự Án TuyaOpen, Partition 8 MB & Cấu Hình Thương Mại

* \[x\] **1.A.1.** Khởi tạo cây thư mục ứng dụng TuyaOpen trong `firmware_esp32/` (`CMakeLists.txt`, `app_default.config` / `config/ESP32_8MB.config`, `include/`, `src/main/`, `src/hal/`, `src/tuya_bridge/`, kèm thư mục stub cho `uart_proto/`, `dp_engine/`, `reliability/`, `factory_test/`) để biên dịch trực tiếp bằng **`tos.py build`**.

* \[x\] **1.A.2.** Khai báo `include/app_config.h` (`PID = "wni0br8molrcsjmo"`, `FW_VER`, `FIRMWARE_KEY = "keyh4r7ygnjjpnq5"` — *lưu ý `tuya_net_mgr.c` truyền `.firmware_key = NULL` khi kích hoạt qua TuyaOpen License để dùng `isFK:false`*, `UART2_BAUD = 115200`, `UART2_TX_PIN = 21`, `UART2_RX_PIN = 22`, hằng số timeout/deadband) và `include/dp_schema.h` (khóa cứng **26 DP chuẩn `DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`**); không hardcode `UUID`/`AuthKey` trong file theo dõi bởi Git.

* \[x\] **1.A.3.** Áp dụng `partitions_8mb.csv` (**8 phân vùng — đã loại bỏ hoàn toàn `mcu_ota` do không triển khai MCU Main OTA**): `nvs` 64 KB, `otadata` 8 KB, `phy_init` 4 KB, `ota_0` 2.5 MB, `ota_1` 2.5 MB, `offline_buf` 256 KB, `coredump` 64 KB, `tuya` 256 KB (`0x7C0000`, dư > 2.3 MB Flash sạch). **Đã đối chiếu trực tiếp mã nguồn `TuyaOpen-esp32` (`tkl_flash.c`)**: `tkl_flash` tìm phân vùng `"tuya"` (`data, 0xAA`) và dùng tối thiểu `0x22000` (136 KB) cho Key + KV + UF, nên cấp `256 KB` (`0x40000`) tại `0x7C0000` khớp layout 8 MB của SDK và không tràn/xung đột.

* \[x\] **1.A.4.** Cấu hình `sdkconfig.defaults` / `tos.py idf menuconfig`: Flash `8MB`, **tắt BT Classic** (chỉ bật BLE 4.2 NimBLE, `BTDM_CTRL_BLE_MAX_CONN=1`), bật **mbedTLS Dynamic Buffer** & tối ưu Wi-Fi RX/TX buffer, bật **Core Dump to Flash**, bật **TWDT = 10s** và **OTA Auto-Rollback (60s)**.

#### B. Xây Dựng Lớp HAL (`hal_board`, `hal_uart`) & Phân Luồng Core 0 / Core 1

* \[x\] **1.B.1.** Triển khai `hal_board.h/.c`:

  * **LED trạng thái mạng nối trực tiếp `GPIO2` của ESP32** (không cần Main MCU làm trung gian): nháy nhanh 250 ms (BLE Pairing), nháy chậm 1500 ms (AP Mode), nháy lỗi/tắt (mất Cloud), sáng đứng (Online). *(Lưu ý phần cứng: `GPIO2` là strapping pin của ESP32 — mạch ngoài chỉ đấu LED tích cực cao kéo xuống GND qua trở, không kéo lên 3.3V để tránh lỗi vào Bootloader khi nạp.)*

  * Nút nhấn Dev `GPIO0` (Debounce 50 ms): nhấn giữ **5 giây** gọi Reset Wi-Fi.

* \[x\] **1.B.2.** Triển khai `hal_uart.h/.c`: khởi tạo sẵn `UART2` (`GPIO21 TX`, `GPIO22 RX`, `115200 bps, 8-N-1`, hardware buffer 2048 B, ISR Event Queue).

* \[x\] **1.B.3.** Triển khai `src/main/tuya_app_main.c` (`user_main()` chuẩn TuyaOpen): đọc NVS + nạp TuyaOpen License (`tuya_authorize_read()` hoặc `secrets_local.h` dev), kiểm tra Core Dump khi boot, khởi tạo `netmgr_init(NETCONN_TYPE_WIFI)` + `tuya_iot_init()` + `tuya_iot_start()`, phân luồng **Core 0** (`task_tuya_iot` 6 KB chạy vòng lặp `tuya_iot_yield(&client)` + Wi-Fi/BLE) và **Core 1** (`task_sys_monitor` Prio 6, in `Free Heap`, `Min Free Heap`, `Stack High Watermark` mỗi 30s).

#### C. Triển Khai Quản Lý Mạng TuyaOpen (`tuya_net_mgr`, `tuya_time_sync`)

* \[x\] **1.C.1.** Cấu hình ghép nối qua `netmgr` / `netcfg` của TuyaOpen: ưu tiên **BLE + Wi-Fi 2.4 GHz Combo (Auto-Discovery)**, dự phòng **Wi-Fi AP Mode (`NETCFG_TUYA_WIFI_AP`)**, **tắt cứng Wi-Fi EZ Mode** *(tắt Kconfig EZ / không đăng ký EZ netcfg)*.

* \[x\] **1.C.2.** Xây dựng **Network State Machine** dựa trên hệ thống sự kiện của TuyaOpen (`TUYA_EVENT_ACTIVATE_SUCCESSED`, `TUYA_EVENT_MQTT_CONNECTED`, `TUYA_EVENT_MQTT_DISCONNECTED`, `TUYA_EVENT_RESET`) để điều khiển trực tiếp LED `GPIO2` và cung cấp sự kiện `NET_CLOUD_ONLINE` sẵn sàng kích hoạt lệnh hỏi trạng thái `0x22` ở Phase 3.

* \[x\] **1.C.3.** Xác minh bảo mật tầng mạng TuyaOpen: bật **LAN Control (`tuya_lan.c`, Protocol v3.5 `AES-128-GCM`)**, Cloud MQTT TLS (`m1-sg.iotbing.com:8883`), đồng thời kiểm chứng thực tế `Free Heap ~90–91 KB` khi Online và `Min Free Heap = 61.5–67.5 KB` khi chạy ổn định *(đỉnh đồng thời lúc pair AP + TLS + LAN tạm chạm `59.2 KB`)*.

* \[x\] **1.C.4.** Triển khai `tuya_time_sync.h/.c`: đồng bộ giờ địa phương `UTC+7` qua API **`tal_time`** (`TUYA_EVENT_TIMESTAMP_SYNC`, `tal_time_get_local_time_custom()`) ngay khi Online (phục vụ trực tiếp cho bộ chạy lịch `eco_schedule` trên ESP32 ở Phase 3).

### 1.3. Kịch Bản Kiểm Thử (Test Cases — Phase 1)

| Mã Test | Hạng mục kiểm thử | Các bước thực hiện | Kết quả kỳ vọng | 
| ----- | ----- | ----- | ----- | 
| **`TC-1.1`** | **Partition 8 MB, Core 0/1 & Ngân sách RAM** | Nạp firmware Phase 1 (`tos.py flash`), theo dõi log boot `UART0` và log 30s của `task_sys_monitor` trong 10 phút **khi đang đồng thời nối Wi-Fi/MQTT TLS + bật BLE**. | Đủ **8 phân vùng** (không còn `mcu_ota`) khớp `0x009000` $\rightarrow$ `0x800000` (khớp `tkl_flash` / `tal_kv` của `TuyaOpen-esp32`); `task_tuya_iot` chạy **Core 0**, `task_sys_monitor` chạy **Core 1**; **`Min Free Heap >= 60 KB`**, không TWDT/Leak. | 
| **`TC-1.2`** | **Pairing BLE Auto-Discovery & Nút Reset `GPIO0`** | Giữ `GPIO0` đủ 5 giây $\rightarrow$ ghép nối Smart Life App qua BLE vào Wi-Fi 2.4 GHz. | LED `GPIO2` nháy nhanh 250 ms $\rightarrow$ Smart Life bật pop-up BLE $\rightarrow$ kết nối `< 30s`, LED sáng đứng, `platform.tuya.com` báo **Online (`Region AY`)**. | 
| **`TC-1.3`** | **Pairing AP Mode & Khóa Tắt EZ Mode** | Chuyển AP Mode, ghép nối qua Hotspot `SmartLife-XXXX`; thử ghép nối bằng EZ Mode. | LED nháy chậm 1500 ms, AP Mode thành công; EZ Mode bị vô hiệu hóa hoàn toàn. | 
| **`TC-1.4`** | **Tự Kết Nối Lại & Đồng Bộ Giờ UTC+7 (`tal_time`)** | Tắt nguồn Router Wi-Fi 2 phút rồi bật lại; kiểm tra log `tuya_time_sync`. | Tự nối lại Cloud `< 60s` không cần reboot; LED chuyển đúng trạng thái; log in đúng giờ Việt Nam (`UTC+7`). | 
| **`TC-1.5`** | **Kiểm Thử Hộp Đen Core Dump (64 KB)** | Kích hoạt lệnh test crash có kiểm soát trong bản Debug và xem log lần boot kế tiếp. | Core Dump ghi thành công vào `0x660000` và `tuya_app_main.c` phát hiện báo log sau reboot. | 

### 1.4. Tiêu Chí PASS (Gate 1 — Mở Khóa Giai Đoạn 2)

| \# | Tiêu chí PASS (Gate 1) | Trạng thái | 
| ----- | ----- | ----- | 
| 1 | `firmware_esp32/` biên dịch bằng `tos.py build` đạt **0 Error**, đúng cấu trúc module và giữ sạch header stub cho Phase 3–5. | `[x]` | 
| 2 | `TC-1.1` **PASS**: Nhận đủ **8 phân vùng** 8 MB (đã bỏ `mcu_ota`), phân bổ đúng Core 0/1 và duy trì **`Min Free Heap >= 60 KB`** (`91,032 B` steady / `61,592–67,492 B` min runtime). | `[x]` | 
| 3 | `TC-1.2` & `TC-1.3` **PASS**: Ghép nối thành công cả **BLE Auto-Discovery** lẫn **AP Mode** (`SmartLife-2851`), LED `GPIO2` chạy trực tiếp trên ESP32 đúng 4 trạng thái, nút `GPIO0` 5s reset OK và **EZ Mode đã tắt cứng**. | `[x]` | 
| 4 | `TC-1.4` & `TC-1.5` **PASS**: Tự phục hồi kết nối sau rớt Wi-Fi, đồng bộ chính xác giờ `UTC+7` qua `tal_time` và phân vùng `coredump` 64 KB hoạt động (`29,604 B` lưu & phát hiện sau reboot). | `[x]` | 

## GIAI ĐOẠN 2 (PHASE 2): CHUẨN HÓA UART 9 BYTE & XÂY DỰNG PC MAIN MCU SIMULATOR (ĐỘC LẬP)

### 2.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)

* **Mục tiêu cốt lõi:** Khóa cứng giao thức **UART Khung Cố Định 9 Byte Phân Nhóm Theo Tần Suất (Phương án 2)** làm hợp đồng duy nhất giữa Main MCU và ESP32, đồng thời xây dựng công cụ **PC Main MCU Simulator** (`tools/pc_mcu_simulator/`) bằng Python chạy qua mạch USB-to-TTL 3.3V (`115200 bps, 8-N-1`) để kiểm thử độc lập ESP32 xuyên suốt Phase 3 $\rightarrow$ Phase 5.

* **Ranh giới thực hiện (Strict Scope):**

  * **Làm trong Phase 2:** Chốt đặc tả 9 byte tại mục **2.2**, lập trình và tự kiểm thử hoàn chỉnh 4 module trong `tools/pc_mcu_simulator/` (UART 9-Byte Engine, Virtual Purifier + Safety Override, Fault Injection, GUI + Packet Sniffer).

  * **Không làm trong Phase 2:** Không sửa bất kỳ file nào trong `firmware_esp32/` đã PASS Gate 1 (**Zero Breaking Changes**).

### 2.2. Tham Chiếu Đặc Tả Giao Thức UART Cố Định 9 Byte (Tách File Độc Lập)

> [!IMPORTANT]
> Toàn bộ đặc tả chi tiết giao thức UART 9 byte (lớp vật lý, cấu trúc khung, hàm Checksum & thuật toán Resync, chi tiết từng lệnh `0x12`/`0x22` và 6 nhóm `0x11, 0x13–0x17, 0x21`, quy tắc Timing/Confirm-State/Safety Override và 13 Golden Test Vectors) đã được tách thành tài liệu **Single Source of Truth** độc lập để dùng chung cho cả kỹ sư **ESP32** và kỹ sư **Main MCU**:
>
> $\rightarrow$ **[ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md](./ĐẶC%20TẢ%20GIAO%20THỨC%20UART%20ESP32%20-%20MAIN%20MCU.md)**

**Tóm tắt nhanh khung giao tiếp áp dụng trong Phase 2–4:**
* **Khung duy nhất 9 byte (`115200 bps, 8-N-1, 3.3V`):** `[0xA0] [DIR] [CMD] [D0] [D1] [D2] [D3] [CHK] [0xAF]`, với `CHK = (DIR + CMD + D0 + D1 + D2 + D3) & 0xFF`.
* **ESP32 $\rightarrow$ Main MCU (`DIR = 0x02`):** `0x12` (Điều khiển & Cài đặt `D0 = 0x01..0x08`) và `0x22` (`D0 = 0x00` Query đủ 6 nhóm, `D0 = 0x21` ACK Reset Wi-Fi — **không dùng Heartbeat**).
* **Main MCU $\rightarrow$ ESP32 (`DIR = 0x01`):** 6 nhóm trạng thái (`0x11` Trạng thái/pH/Lỗi, `0x13` 4 mức nhiệt `40–95°C`, `0x14` TDS, `0x15` 4 mức lưu lượng `15–100 × 10 mL`, `0x16` 4 tầng lõi, `0x17` Tổng nước) + `0x21` (Reset Wi-Fi).

### 2.3. Kiến Trúc Module Nội Bộ Của PC Main MCU Simulator

```
tools/pc_mcu_simulator/
├── requirements.txt           pyserial, pytest
├── serial_protocol.py         [Module 1] Driver COM (Thread riêng) + Parser cố định 9 byte (0xA0...0xAF)
├── frame_codec.py             [Module 2] Encode/Decode 6 nhóm 9 byte (0x11, 0x13–0x17) & lệnh 0x12/0x21/0x22
├── virtual_purifier.py        [Module 3] State máy RO nóng nhanh + 4 mức nhiệt/lưu lượng + Safety Override + Fault Injection
├── main_sim.py                [Module 4] Giao diện điều khiển (Tkinter GUI) + Packet Sniffer (Hex + Decoded)
└── tests/
    └── test_simulator.py      Bộ Unit Test tự động (pytest)

```

### 2.4. Checklist Hạng Mục Thực Hiện Chi Tiết

#### A. Lớp Giao Thức 9 Byte & Bộ Đóng Gói (`serial_protocol.py`, `frame_codec.py`)

* \[x\] **2.A.1.** Khởi tạo môi trường Python (`Python 3.10+`, `pyserial`, `pytest`) trong `tools/pc_mcu_simulator/`.

* \[x\] **2.A.2.** Xây dựng `serial_protocol.py`: đọc bất đồng bộ ở thread riêng (`115200 bps, 8-N-1`), tìm byte đầu `0xA0`, kiểm tra đủ 9 byte, byte cuối `0xAF` và `CHK = Sum(byte 1..6) & 0xFF`; sai định dạng hoặc nhiễu tự trượt 1 byte để resync.

* \[x\] **2.A.3.** Xây dựng `frame_codec.py`: đóng gói/giải mã chính xác toàn bộ lệnh `0x12`, `0x22`, `0x21` và **6 nhóm trạng thái `0x11`, `0x13`, `0x14`, `0x15`, `0x16`, `0x17`** theo đúng bảng mục **2.2**.

#### B. Mô Hình Máy Lọc Nước, Safety Override & Fault Injection (`virtual_purifier.py`)

* \[x\] **2.B.1.** Khởi tạo trạng thái mặc định hợp lệ (`ph_power_level = 4`, `temp_level = [45, 55, 75, 95°C]`, `vol_level = [150, 250, 500, 1000 mL]`) và xử lý phản hồi tự động khi nhận `0x22`:

  * Nhận `0x22` (`D0 = 0x00`): tự động gửi lần lượt đúng **6 khung 9 byte** (`0x11`, `0x13`, `0x14`, `0x15`, `0x16`, `0x17`). *(Không xử lý Heartbeat.)*

* \[x\] **2.B.2.** Xây dựng **Engine Safety Override & Validate cài đặt** khi nhận `0x12`:

  * Nếu đang bật lỗi cấm gia nhiệt (`Bit 0` E0 kết nối 2 board, `Bit 1` E1 tràn nước, `Bit 2` E2 nước yếu `<= 350 ml`, `Bit 3` E3 cảm biến nhiệt, `Bit 4` E4 không làm nóng, hoặc `Bit 5` E5 quá nhiệt/phì hơi) mà nhận lệnh bật nóng (`D0 = 0x01, D1 = 0x01`) $\rightarrow$ **từ chối**, giữ `switch_hot = 0` và phát ngay **1 khung `0x11` duy nhất** chứa `FLAGS` thật + `ph_power_level` + `fault`.

  * Khi nhận `temp_level` (`D0 = 0x05`, `D1 = 1..4`, `D2 = 40..95` chia hết `5`) $\rightarrow$ cập nhật cấp nhiệt tương ứng và phát khung `0x13` *(nếu ngoài dải hoặc sai bước `5` thì từ chối và trả `0x13` cũ)*.

  * Khi nhận `vol_level` (`D0 = 0x08`, `D1 = 1..4`, `D2 = 15..100` chia hết `5`) $\rightarrow$ cập nhật cấp lưu lượng tương ứng và phát khung `0x15` *(nếu ngoài dải hoặc sai bước `5` thì từ chối và trả `0x15` cũ)*.

  * Khi nhận `ph_power_level` (`D0 = 0x06`, `D1 = 1..6`) $\rightarrow$ cập nhật và phát khung `0x11`.

  * Khi nhận `reset_filter` (`D0 = 0x07, D1 = 1..4`) $\rightarrow$ reset tầng lõi tương ứng về `100%` và phát khung `0x16`.

* \[x\] **2.B.3.** Tích hợp 3 chế độ **Fault Injection** & nút lệnh chủ động:

  * Bật/tắt từng bit lỗi `fault` (`Bit 0` $\rightarrow$ `Bit 7` ứng với `E0..E7`, và `Bit 8` `mcu_comm_lost`, mở rộng tới 16 bit).

  * **Noise Generator:** Tự động gửi khung `0x14` (`tds_in` và `tds_out` dao động `±1–2 ppm` mỗi giây) để test bộ lọc Deadband TDS (`>= 3 ppm`) và Throttling ở Phase 4.

  * **Mute UART:** Ngừng phản hồi mọi gói tin (`0x12` và `0x22`) để test Retry 3 lần fail-fast ở Phase 3 và cơ chế tự bật cờ `Bit 8 (mcu_comm_lost)` ở Phase 5.

  * Nút gửi **Reset Wi-Fi (`0x21`, BLE hoặc AP)**.

#### C. Giao Diện Điều Khiển, Packet Sniffer & Tự Kiểm Thử (`main_sim.py`, `tests/`)

* \[x\] **2.C.1.** Xây dựng giao diện Tkinter `main_sim.py`: chọn cổng COM, chỉnh 4 mức nhiệt/4 mức lưu lượng/cấp pH/thanh trượt TDS/tổng nước/4 lõi lọc (gửi đúng nhóm tương ứng `0x11`/`0x13`/`0x14`/`0x15`/`0x16`/`0x17`), bảng bật/tắt Fault Injection và cửa sổ **Packet Sniffer 9-Byte** (Timestamp + TX/RX + 9 byte Hex + Giải mã dễ đọc).

* \[x\] **2.C.2.** Hỗ trợ xuất log phiên test ra `.log` / `.csv` và hoàn thiện bộ Unit Test `tests/test_simulator.py` (`pytest`).

### 2.5. Kịch Bản Kiểm Thử (Test Cases — Phase 2)

| Mã Test | Hạng mục kiểm thử | Các bước thực hiện | Kết quả kỳ vọng | 
| ----- | ----- | ----- | ----- | 
| **`TC-2.1`** | **Độ bền Parser 9-Byte & Resync** | Chạy `pytest`: bơm gói 9 byte chuẩn, gói cắt mảnh, byte rác có chứa `0xA0` giả, gói sai Checksum, gói sai byte đuôi `0xAF`. | Parser bắt đúng 100% gói hợp lệ, tự trượt resync qua byte rác, không văng Exception. | 
| **`TC-2.2`** | **Encode/Decode chuẩn 6 nhóm & lệnh điều khiển** | Chạy `pytest`: kiểm tra toàn bộ `0x11`, `0x13`, `0x14`, `0x15`, `0x16`, `0x17`, `0x12`, `0x21`, `0x22` khớp đúng bộ 13 Golden Test Vectors trong file **`ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md` (Mục 6)**. | 100% khung 9 byte khớp bit-by-bit với đặc tả và tính đúng Checksum. | 
| **`TC-2.3`** | **Safety Override, Validate cài đặt & Fault Injection** | Bật `Bit 2 (E2 nước yếu)` trên Simulator, bơm lệnh `A0 02 12 01 01 00 00 16 AF` (bật nóng); bơm lệnh cài nhiệt sai bước (`43°C`) và cài lưu lượng chuẩn (`250 mL`); thử Noise Generator và Mute UART. | Simulator từ chối bật nóng và xuất đúng 1 khung `0x11` (`A0 01 11 00 04 00 04 1A AF`); từ chối nhiệt sai bước `5`; cập nhật đúng `vol_level_2 = 250 mL` trả `0x15`; Noise Generator bắn `0x14` đều 1s/lần; Mute UART im lặng hoàn toàn. | 
| **`TC-2.4`** | **Kiểm thử UART Loopback vật lý (115200 bps)** | Nối tắt `TX` $\leftrightarrow$ `RX` trên USB-to-TTL 3.3V, chạy Loopback bắn liên tục 100 khung 9 byte qua `main_sim.py`. | Nhận đủ **100/100 gói** không lỗi Checksum; Sniffer log mượt và xuất được file `.csv`. | 

### 2.6. Tiêu Chí PASS (Gate 2 — Mở Khóa Giai Đoạn 3)

| \# | Tiêu chí PASS (Gate 2) | Trạng thái | 
| ----- | ----- | ----- | 
| 1 | Toàn bộ 4 module trong `tools/pc_mcu_simulator/` tuân thủ đúng **khung cố định 9 byte** mục **2.2** và **không sửa bất kỳ file nào trong `firmware_esp32/`** đã PASS Gate 1. | `[x]` | 
| 2 | `TC-2.1` $\rightarrow$ `TC-2.3` **PASS 100%** qua `pytest` (0 Failed, 0 Error). | `[x]` | 
| 3 | `TC-2.4` **PASS**: Loopback vật lý 3.3V ở `115200 bps` đạt **100/100 gói** toàn vẹn, đủ 3 kịch bản Fault Injection sẵn sàng cắm vào `UART2` của ESP32. | `[x]` | 

## GIAI ĐOẠN 3 (PHASE 3): MODULE UART 9-BYTE NON-BLOCKING & LUỒNG ĐIỀU KHIỂN DP (CONFIRM-STATE)

### 3.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)

* **Mục tiêu cốt lõi:** Kết nối vật lý **`ESP32-WROOM-32E-N8 (UART2)`** $\leftrightarrow$ **`PC Main MCU Simulator`** qua mạch USB-to-TTL 3.3V (`115200 bps, 8-N-1`), hoàn thiện tầng giao thức **UART cố định 9 byte** (`uart_proto/` — không Heartbeat), tầng chuyển đổi DP (`tuya_dp_adapter`), bộ chạy lịch cục bộ **`eco_schedule` trên ESP32** và cơ chế **Confirm-State** để điều khiển & đồng bộ 2 chiều đủ **26 DP chuẩn (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`)**.

* **Ranh giới thực hiện (Strict Scope):**

  * **Làm trong Phase 3:** Triển khai `src/uart_proto/` (`uart_parser.c`, `uart_tx_mgr.c`), `src/tuya_bridge/tuya_dp_adapter.c`, `src/dp_engine/dp_confirm.c`, `src/dp_engine/eco_scheduler.c`; kích hoạt 3 task trên **Core 1** (`task_uart_rx` P12, `task_uart_tx` P11, `task_dp_engine` P9).

  * **Không làm trong Phase 3:** Không sửa `partitions_8mb.csv`, lớp `hal/` hay `tools/pc_mcu_simulator/` (**Zero Breaking Changes**). Chưa bật bộ lọc Deadband/Throttling (Phase 4) và chưa bật cảnh báo mất UART (`Bit 8`) / Offline Ring-Buffer / OTA ESP32 / Factory Test (Phase 5).

### 3.2. Checklist Hạng Mục Thực Hiện Chi Tiết

#### A. Module UART 9-Byte Parser Non-Blocking (`src/uart_proto/uart_parser.c` — `task_uart_rx`, Core 1, Prio 12)

* \[x\] **3.A.1.** Khởi tạo **Ring-Buffer tĩnh 512 byte** (cấp phát tĩnh trên BSS, không `malloc/free`) nhận dữ liệu từ `hal_uart` ISR Event Queue.

* \[x\] **3.A.2.** Xây dựng **Parser khung cố định 9 byte** (`0xA0 | DIR=0x01 | CMD | D0..D3 | CHK | 0xAF`): chờ đủ 9 byte kể từ `0xA0`, kiểm tra `DIR == 0x01`, **`CMD` thuộc danh sách hợp lệ (`0x11, 0x13, 0x14, 0x15, 0x16, 0x17, 0x21`)**, `byte[8] == 0xAF` và `CHK == Sum(byte[1..6]) & 0xFF`; nếu sai lập tức trượt 1 byte tìm `0xA0` kế tiếp (chống nhận nhầm khung giả khi resync, code gọn `< 60` dòng C).

* \[x\] **3.A.3.** Điều phối gói 9 byte hợp lệ theo đúng `switch(CMD)`:

  * `0x11`, `0x13`, `0x14`, `0x15`, `0x16`, `0x17`: Thông báo đã có phản hồi UART (xóa cờ mất giao tiếp nếu có ở Phase 5), báo ACK cho `uart_tx_mgr` nếu đang chờ xác nhận `0x12`, và đẩy struct `mcu_group_frame_t` vào Queue của `task_dp_engine`.

  * `0x21`: Gửi ngay ACK `0x22 (D0 = 0x21)` xuống `uart_tx_mgr`, sau đó gọi `tuya_net_mgr` kích hoạt Reset Wi-Fi (BLE Pairing nếu `D0 = 0x00`, AP Mode nếu `D0 = 0x01`).

#### B. Module Quản Lý Truyền UART 9 Byte & Retry (`src/uart_proto/uart_tx_mgr.c` — `task_uart_tx`, Core 1, Prio 11)

* \[x\] **3.B.1.** Tạo FreeRTOS Queue (`tx_cmd_queue`, FIFO) nhận yêu cầu đóng khung 9 byte (`0x12`, `0x22`) + tính `CHK` và phát ra `UART2`.

* \[x\] **3.B.2.** Triển khai cơ chế **Timeout 500 ms + Retry tối đa 3 lần** cho lệnh điều khiển `0x12` *(gọn nhẹ do không còn xung đột với Heartbeat)*:

  * Chờ nhận khung xác nhận tương ứng (`0x11` cho công tắc & `ph_power_level`, `0x13` cho 4 mức nhiệt nóng nhanh, `0x15` cho 4 mức lưu lượng nóng nhanh, `0x16` cho reset lõi) và kiểm tra ngữ nghĩa phản hồi (giá trị đích đã khớp **hoặc** có cờ `fault` Safety Override).

  * Quá 3 lần không phản hồi thì hủy **fail-fast**, ghi log, **báo ngược lại trạng thái thực tế hiện có trong Shadow lên App** (tránh UI kẹt ở trạng thái giả) và tiếp tục Queue *(sẵn sàng kích hoạt cờ `Bit 8: mcu_comm_lost` ở Phase 5)*.

* \[x\] **3.B.3.** Cài đặt đồng bộ khởi tạo tự động *(không dùng Heartbeat định kỳ)*:

  * Ngay khi vào `NET_CLOUD_ONLINE` (sau boot hoặc reconnect): gửi 1 gói `0x22 (D0 = 0x00)` để Main MCU trả đủ **6 khung (`0x11`, `0x13`, `0x14`, `0x15`, `0x16`, `0x17`)**, đồng bộ tức thì toàn bộ **26 DP** lên Smart Life App.

#### C. Module Ánh Xạ DP, Confirm-State & Bộ Chạy Lịch `eco_schedule` (`tuya_dp_adapter.c`, `dp_confirm.c`, `eco_scheduler.c` — `task_dp_engine`, Core 1, Prio 9)

* \[x\] **3.C.1.** Triển khai `tuya_dp_adapter.c`: ánh xạ 2 chiều giữa **6 nhóm khung 9 byte** và API DP của **TuyaOpen** — nhận chiều xuống qua `TUYA_EVENT_DP_RECEIVE_OBJ` (`dp_obj_recv_t`) & `TUYA_EVENT_DP_RECEIVE_RAW` (cho `DP 104`), đẩy chiều lên bằng `tuya_iot_dp_obj_report()` & `tuya_iot_dp_raw_report()` cho đầy đủ **26 DP chuẩn mục 0.3** (`DP 1–6, 9, 15, 17–21, 23, 30, 101, 102, 104–112`), kèm kiểm tra hợp lệ đầu vào trước khi đóng khung `0x12`:

  * `DP 105–108` (`temp_level_1..4`): kiểm tra `40 <= temp <= 95` và `temp % 5 == 0`.
  * `DP 109–112` (`volume_level_1..4`): kiểm tra `150 <= vol <= 1000` và `vol % 50 == 0`, quy đổi `D2 = vol / 10`.
  * `DP 102` (`ph_power_level`): kiểm tra `1 <= ph_level <= 6` (mặc định `4`).
  * `DP 19/17/18/20` (`pp/ro/cto/cbpa_filter_reset`, `Bool == true`): ánh xạ **`DP 19 -> D1=0x01`, `DP 17 -> D1=0x02`, `DP 18 -> D1=0x03`, `DP 20 -> D1=0x04`**; khi `0x16` xác nhận `100%` thì đồng thời nhả cờ DP reset về `false`.
  * `DP 3 / DP 5 / DP 4 / DP 6` (`filter_life_1..4`): ánh xạ đúng thứ tự `0x16 D0=DP3(pp), D1=DP5(ro), D2=DP4(cto), D3=DP6(cbpa)`.

* \[x\] **3.C.2.** Khóa cứng nguyên tắc **Confirm-State (State Truthfulness)** trong `dp_confirm.c`:

  * Khi App gửi lệnh điều khiển (`DP 15, 17–21, 30, 101, 102, 105–112`), ESP32 **tuyệt đối không tự báo trạng thái giả lên Cloud**, bật cờ **`pending_confirm_mask`** tương ứng và đóng khung 9 byte `0x12` đẩy xuống Main MCU / Simulator.

  * Khi nhận khung xác nhận thực tế (`0x11`/`0x13`/`0x15`/`0x16`), `task_dp_engine` **bắt buộc Force-Report** trạng thái thật lên Smart Life App trong **`< 500 ms`** (kể cả trường hợp bị Safety Override từ chối giữ nguyên trạng thái cũ) rồi xóa cờ `pending_confirm_mask`.

* \[x\] **3.C.3.** Triển khai `eco_scheduler.c` chạy trực tiếp trên ESP32 với đầy đủ xử lý biên (Edge Cases):

  * Khi App gửi `DP 104 (eco_schedule)` 6 byte Raw, ESP32 kiểm tra hợp lệ khung giờ, lưu vào NVS và xác nhận ngược lên App (không cần gửi Raw xuống Main MCU).

  * **Khóa đồng hồ hợp lệ:** Chỉ thực thi lịch khi `tuya_time_sync` đã đồng bộ được thời gian hợp lệ (`year >= 2025`, `UTC+7`).

  * **Xử lý khung giờ qua nửa đêm & cúp điện:** Với khung vắt qua 2 ngày (VD `22:30`–`06:00`), `Days_Mask` tính theo ngày bắt đầu khung ngủ; đối chiếu theo khoảng trạng thái (interval) để không bỏ lỡ lệnh tắt nếu cúp điện qua mốc giờ, nhưng tôn trọng thao tác bật/tắt thủ công của người dùng trong khung giờ đó.

  * **Bảo toàn trạng thái trước khi ngủ:** Lưu trạng thái `switch_hot`/`switch_cold` trước khi vào giờ Eco để đến giờ thức chỉ tự động bật lại các khối trước đó đang bật (không tự ý bật khối người dùng vốn đã tắt).

### 3.3. Kịch Bản Kiểm Thử (Test Cases — Phase 3)

| Mã Test | Hạng mục kiểm thử | Các bước thực hiện | Kết quả kỳ vọng | 
| ----- | ----- | ----- | ----- | 
| **`TC-3.1`** | **Đồng bộ 6 nhóm lúc Online (`0x22`) & Xác minh tắt Heartbeat** | 1\. Nối `UART2` ESP32 vào PC Simulator (`main_sim.py`).  2\. Cấp nguồn ESP32 cho tới khi LED `GPIO2` sáng đứng Online và theo dõi Sniffer trong 60 giây không thao tác. | Sniffer bắt đúng 1 gói `0x22 (D0=0x00)` $\rightarrow$ Simulator trả đúng **6 gói 9 byte** (`0x11, 0x13, 0x14, 0x15, 0x16, 0x17`); Smart Life hiện đủ **26 DP**; trong 60 giây chờ **0 gói Heartbeat** phát sinh trên đường dây UART. | 
| **`TC-3.2`** | **Điều khiển 2 chiều đủ 26 DP chuẩn** | Từ Smart Life App thao tác lần lượt: `switch_hot`, `switch_cold`, `child_lock`, `wash`, `ph_power_level = 5`, `temp_level_3 = 75`, `volume_level_2 = 250`, bấm `Reset` lõi RO (`DP 17 ro_filter_reset = true`); trên Simulator đổi `tds_out = 12`, `water_total = 50`. | 100% lệnh đi xuống qua khung 9 byte `0x12` và phản hồi qua `0x11`/`0x13`/`0x14`/`0x15`/`0x16`/`0x17` chính xác tuyệt đối; `ph_power_level = 5`, `temp_level_3 = 75°C`, `volume_level_2 = 250 mL`, tầng lõi RO (`DP 5`) reset về `100%` và `DP 17` nhả về `false`. | 
| **`TC-3.3`** | **Confirm-State & Safety Override trong 1 gói `0x11`** | 1\. Bật `Bit 2 (e2_low_flow — E2 nước yếu <= 350 ml)` trên PC Simulator.  2\. Bấm bật `switch_hot = ON` trên Smart Life App. | Simulator trả đúng **1 khung 9 byte `0x11`** (`switch_hot=0`, `ph_power_level=4`, `fault=0x0004`); UI Smart Life tự trả nút nóng về `OFF` kèm cảnh báo `E2` (nước yếu) trong **`< 1 giây`**. | 
| **`TC-3.4`** | **Retry 3 lần cho `0x12`, Fail-Fast & `eco_schedule`** | 1\. Bật **Mute UART** trên Simulator, bấm bật `switch_cold` trên App.  2\. Tắt Mute UART, cài `eco_schedule` trên App vào khung giờ cận kề (sau 2 phút). | Khi Mute UART: ESP32 phát `0x12` đúng **1 lần đầu + 3 lần Retry** (\~500 ms) rồi fail-fast, đẩy lại trạng thái Shadow cũ về App không treo Queue; đến giờ `eco_schedule`, ESP32 tự bắn lệnh `0x12` tắt nóng/lạnh xuống Simulator đúng phút. | 
| **`TC-3.5`** | **Reset Wi-Fi từ Main MCU (`0x21`) & Chống nhiễu Parser** | 1\. Bấm gửi `0x21` từ Simulator.  2\. Bơm byte rác (có chứa `0xA0` giả) xen kẽ gói thật trên `UART2`. | ESP32 trả ACK `0x22 (D0=0x21)`, xóa Wi-Fi và vào BLE Pairing (LED `GPIO2` nháy 250 ms); Parser resync sạch, không Crash, **`Min Free Heap >= 60 KB`**. | 

### 3.4. Tiêu Chí PASS (Gate 3 — Mở Khóa Giai Đoạn 4)

| \# | Tiêu chí PASS (Gate 3) | Trạng thái | 
| ----- | ----- | ----- | 
| 1 | 3 task Core 1 (`task_uart_rx` P12, `task_uart_tx` P11, `task_dp_engine` P9) chạy ổn định đúng chuẩn **khung cố định 9 byte (không Heartbeat)**, không phá vỡ `partitions_8mb.csv` hay `hal/` (**Zero Breaking Changes**; `pc_mcu_simulator/` chỉ bổ sung nút `Inject UART Noise` theo yêu cầu và đạt `17/17 pytest PASS`). | `[x]` | 
| 2 | `TC-3.1` & `TC-3.2` **PASS**: Đồng bộ đủ **6 nhóm** lúc Online, không phát sinh Heartbeat và điều khiển 2 chiều đủ **26 DP chuẩn** chính xác 100% (`log_4` & phiên `15:39` ngày `25/12/2026`). | `[x]` | 
| 3 | `TC-3.3` **PASS**: Nguyên tắc **Confirm-State** hoạt động khép kín trong 1 khung `0x11` — khi Safety Override (`E2`) từ chối, App tự trả về trạng thái thật kèm cờ `fault` trong `< 1 giây` (`log_4` `14:47:29`). | `[x]` | 
| 4 | `TC-3.4` & `TC-3.5` **PASS**: Retry `1 + 3` lần cho `0x12` fail-fast hoàn tác UI không treo Queue (`log_4` `14:48:21`); `eco_schedule` chạy cục bộ chính xác tới giây `:00` (`16:11->16:13`); `0x21` Reset Wi-Fi BLE & 3 lần bơm nhiễu `0xA0` giả / xé mảnh `0x14` resync sạch (`16:29–16:31`). **Đo thực tế SRAM:** `RAM` vận hành ổn định `CLOUD_ONLINE` đạt **`79,184–79,196 B` (`~77.3 KB` $\ge 60 KB$)**; đáy tức thời khi BLE Pairing + TLS handshake (`DayMin`) là **`45,636 B` (`~44.6 KB`)**. | `[x]` | 

## GIAI ĐOẠN 4 (PHASE 4): TỐI ƯU THƯƠNG MẠI (RAM SHADOW, DEADBAND/THROTTLING & LAN/BLE LOCAL)

### 4.1. Mục Tiêu & Ranh Giới Module (Zero Breaking Changes)

* **Mục tiêu cốt lõi:** Nâng cấp firmware từ mức chạy thông luồng (Phase 3) lên **chuẩn vận hành thương mại dài hạn**: lưu trữ trạng thái chuẩn 26 DP trong **RAM Device Shadow** (có Mutex bảo vệ), chặn spam băng thông Cloud từ cảm biến TDS/lượng nước bằng bộ lọc **Deadband + Throttling + Urgent Bypass + Batch Coalescing + Inactivity Trailing Flush**, đồng thời kiểm chứng hoàn chỉnh **LAN Control v3.5 (`tuya_lan.c`, `AES-128-GCM`, `< 50 ms`)** khi mất Internet và đánh giá **BLE Local Fallback** *(tùy chọn theo năng lực phiên bản TuyaOpen)*.

* **Ranh giới thực hiện (Strict Scope):**

  * **Làm trong Phase 4:** Triển khai `src/dp_engine/dp_shadow.h/.c`, `src/dp_engine/dp_filter.h/.c`, ghép bộ lọc vào đường dữ liệu của `task_dp_engine` (Core 1, Prio 9), bổ sung thống kê hiệu quả lọc vào `task_sys_monitor` và cấu hình/kiểm chứng định tuyến LAN v3.5 + khảo sát BLE Local trong `src/tuya_bridge/`.

  * **Không làm trong Phase 4:** Tuyệt đối **không sửa** `partitions_8mb.csv`, lớp `hal/`, module `uart_proto/` (khung 9 byte) hay `tools/pc_mcu_simulator/` đã PASS Gate 1–3 (**Zero Breaking Changes**). Chưa bật cảnh báo mất UART (`Bit 8`), bộ đệm ngoại tuyến Flash `offline_buf` (256 KB), OTA ESP32 hay Factory Test Mode (dành cho Phase 5).

### 4.2. Ma Trận Chính Sách Lọc Dữ Liệu (Deadband, Throttling & Urgent Bypass)

> \[!IMPORTANT\]
> **Nguyên tắc vàng:** Mọi sự kiện liên quan đến **an toàn, lỗi thiết bị hoặc thao tác cài đặt/điều khiển của người dùng** (`0x11, 0x13, 0x15`, reset lõi `0x16`) phải xuyên qua bộ lọc ngay lập tức (**Urgent Bypass `< 500 ms`**). Bộ lọc **Deadband + Throttling** tập trung xử lý triệt để dữ liệu cảm biến `0x14 (TDS)` và tích lũy `0x17 (water_total)` để tiết kiệm băng thông MQTT và hạn mức Cloud Tuya.

| Nhóm UART 9-Byte | DP áp dụng | Chế độ lọc | Ngưỡng Deadband (Δ) | Chu kỳ Throttling | Quy tắc đồng bộ lên Cloud / LAN |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **`0x11`** *(Trạng thái, pH & Lỗi)* | `DP 101, 21, 15, 30` (công tắc), `DP 102` (`ph_power_level`), `DP 23` (`fault`) | **Urgent Bypass** | Bất kỳ thay đổi (`!=`) **hoặc** `pending_confirm_mask` bật | **0 ms (Tức thời `< 500 ms`)** | Đẩy ngay không chờ chu kỳ (kể cả khi Safety Override giữ nguyên trạng thái cũ). |
| **`0x13`** *(4 mức nhiệt nóng nhanh)* | `DP 105–108` (`temp_level_1..4`) | **Urgent Bypass** | Bất kỳ thay đổi (`!=`) **hoặc** `pending_confirm_mask` bật | **0 ms (Tức thời `< 500 ms`)** | Xác nhận ngay sau khi Main MCU trả khung `0x13` (đảm bảo Confirm-State mượt trên UI App). |
| **`0x15`** *(4 mức lưu lượng nóng nhanh)* | `DP 109–112` (`volume_level_1..4`) | **Urgent Bypass** | Bất kỳ thay đổi (`!=`) **hoặc** `pending_confirm_mask` bật | **0 ms (Tức thời `< 500 ms`)** | Xác nhận ngay sau khi Main MCU trả khung `0x15` (đảm bảo Confirm-State mượt trên UI App). |
| **`0x14`** *(Chất lượng TDS)* | `DP 2` (`tds_in`), `DP 1` (`tds_out`) | **Deadband + Throttling** | **`>= 3 ppm`** | **15–30 giây** *(khi có luồng `0x14` liên tục)* | Chặn triệt để nhiễu dao động `±1–2 ppm` từ đầu đo TDS; sau **30 giây ngừng nhận biến động `0x14`** (kết thúc phiên lọc), kích hoạt **Inactivity Trailing Flush** chốt giá trị TDS cuối cùng. |
| **`0x16`** *(4 Tầng lõi lọc)* | `DP 3, 5, 4, 6` (`filter_life_1..4`) | **Change-Only** *(Urgent nếu Reset)* | **`>= 1%`** *(hoặc `pending_confirm_mask` bật)* | Theo thay đổi thực tế | Giảm tự nhiên: chỉ báo khi đổi `>= 1%`. Nếu tăng nhảy về `100%` (sau reset `DP 17–20`): **Urgent Bypass `< 500 ms`**. |
| **`0x17`** *(Tổng lượng nước)* | `DP 9` (`water_total`) | **Change-Only + Throttling nhẹ** | **`>= 1 L`** | **15–30 giây** *(gom Batch với `0x14`)* | Chỉ đẩy khi tăng `>= 1 L`; tự gom chung Batch với `0x14` nếu phát sinh gần nhau và chốt ngay trong **Inactivity Trailing Flush**. |

### 4.3. Checklist Hạng Mục Thực Hiện Chi Tiết

#### A. Thiết Kế RAM Device Shadow Thread-Safe (`src/dp_engine/dp_shadow.h/.c`)

* \[x\] **4.A.1.** Định nghĩa cấu trúc tĩnh `device_shadow_t` trên vùng nhớ BSS (tuyệt đối không `malloc/free`), lưu tách biệt 2 bản sao đầy đủ **26 DP** kèm cờ xác nhận:

  * `mcu_actual`: Trạng thái thực tế mới nhất giải mã từ **6 nhóm khung 9 byte** (`0x11, 0x13, 0x14, 0x15, 0x16, 0x17`).

  * `cloud_reported`: Trạng thái gần nhất đã báo cáo thành công lên TuyaOpen Cloud/LAN, kèm timestamp `last_report_ms` và `last_tds_rx_ms` cho bộ lọc cảm biến.

  * `pending_confirm_mask`: Bitmask đánh dấu các lệnh điều khiển `0x12` đang chờ xác nhận từ Main MCU để buộc bộ lọc Force-Report bất kể trạng thái có đổi hay không.

* \[x\] **4.A.2.** Bọc toàn bộ thao tác đọc/ghi `device_shadow_t` bằng FreeRTOS **Mutex (`xSemaphoreCreateMutex`, timeout `100 ms`)** để đảm bảo an toàn đa luồng giữa `task_dp_engine` (Core 1), `eco_scheduler` và các callback sự kiện từ TuyaOpen (Core 0).

* \[x\] **4.A.3.** Hỗ trợ cờ `force_sync_all`: tự động bật khi ESP32 vừa boot Online, vừa reconnect Cloud hoặc vừa nhận đủ **6 khung** sau lệnh `0x22 (D0 = 0x00)` để đồng bộ đầy đủ **26 DP** một lần mà không bị Deadband chặn.

#### B. Bộ Lọc Deadband, Throttling, Urgent Bypass & Batch Coalescing (`src/dp_engine/dp_filter.h/.c`)

* \[x\] **4.B.1.** Triển khai hàm `dp_filter_evaluate()` so sánh `mcu_actual` với `cloud_reported` theo đúng **Ma trận mục 4.2**:

  * Nhánh **Urgent Bypass**: phát hiện thay đổi ở `0x11` (`FLAGS`, `ph_power_level`, `fault`), cài đặt `0x13` (`temp_level_1..4`), cài đặt `0x15` (`volume_level_1..4`), reset lõi `0x16`, **hoặc có cờ `pending_confirm_mask` đang bật** $\rightarrow$ đánh dấu báo cáo tức thời (`< 500 ms`).

  * Nhánh **Deadband + Throttling**: kiểm tra `|ΔTDS| >= 3 ppm` (`0x14`) và `Δwater_total >= 1 L` (`0x17`) kết hợp chu kỳ `15–30s`.

* \[x\] **4.B.2.** Triển khai **Batch DP Coalescing**: gom tất cả các DP đủ điều kiện trong cùng một chu kỳ vào **1 mảng `dp_obj_t[]` duy nhất** và gọi 1 lần `tuya_dp_adapter_report_batch()` (gọi `tuya_iot_dp_obj_report()`) thay vì bắn nhiều gói MQTT rời rạc.

* \[x\] **4.B.3.** Triển khai **Inactivity Trailing Flush (Chốt số liệu cuối phiên lọc)**: sau **30 giây** kể từ gói `0x14` biến động gần nhất mà không có thêm cập nhật mới (hoặc khi `water_total` tăng chốt phiên), tự động đẩy chốt giá trị `tds_in`/`tds_out` và `water_total` còn chênh lệch so với `cloud_reported` một lần duy nhất.

* \[x\] **4.B.4.** Bổ sung bộ đếm quan trắc vào `task_sys_monitor` (in mỗi 30s): tổng khung UART nhận (`uart_rx_cnt`), tổng gói báo cáo Cloud (`cloud_tx_cnt`) và **tỷ lệ tiết kiệm băng thông (`saved_%`)** để định lượng hiệu quả bộ lọc.

#### C. Khóa Chuẩn LAN Control v3.5 & Khảo Sát BLE Local Fallback (`src/tuya_bridge/`)

* \[x\] **4.C.1.** Xác minh cấu hình TuyaOpen bật và khóa cứng **LAN Control (`tuyaopen-core/iot-core/lan/tuya_lan.c` + `tuya_protocol.c`, Protocol v3.5 `AES-128-GCM`, TCP `6668` / UDP `7000` encrypted discovery)** — tuyệt đối **không cho phép hạ cấp xuống v3.3** (đã khóa cứng kiểm tra `TUYA_LPV35` trong `tuya_net_mgr.c`).

* \[x\] **4.C.2.** Đảm bảo mọi lệnh điều khiển nhận từ **Cloud MQTT (`DP_CMD_MQ=1`)**, **LAN v3.5 (`DP_CMD_LAN=0`)** và **BLE Local (`DP_CMD_BT=5`)** đều đi chung một đường ống duy nhất: `tuya_dp_adapter` $\rightarrow$ `uart_tx_mgr (0x12)` $\rightarrow$ `Confirm-State (0x11/0x13/0x15/0x16)` $\rightarrow$ `dp_shadow` (không có đường tắt báo trạng thái giả; đã mở `tuya_dp_can_report_tuya()` cho cả Wi-Fi lẫn BLE Local và đồng bộ bàn giao `BLE <-> Cloud`).

* \[x\] **4.C.3.** Kiểm tra bảo toàn cấu hình Wi-Fi & **BLE Local Fallback**: đã khảo sát mã nguồn `TuyaOpen` và nghiệm thu thực tế (`log_6.log` + Monitor ESP32 `29/12/2026`) — khi tắt Wi-Fi (`BLE_LOCAL_ONLY`), ESP32 không xóa NVS, mở lại BLE `ENABLE_BT_CTRL=1` ghép đôi `< 3s` (đồng bộ Batch 25 DP, điều khiển 2 chiều `kenh=BLE_Local[5]` mượt); khi bật lại Wi-Fi (`RD-PHI`), ESP32 tự nối lại `WIFI_NO_CLOUD -> CLOUD_ONLINE`, tắt quảng bá BLE và đồng bộ `0x22` + Batch 25 DP. RAM vận hành ổn định `74–82 KB` (`> 60 KB`; `DayMin` thoáng qua lúc khởi động boot là `48,704 B`).

### 4.4. Kịch Bản Kiểm Thử (Test Cases — Phase 4)

| Mã Test | Hạng mục kiểm thử | Các bước thực hiện | Kết quả kỳ vọng | 
| ----- | ----- | ----- | ----- | 
| **`TC-4.1`** | **Deadband & Chống nhiễu TDS (`Noise Generator`)** | 1\. Nối `UART2` vào PC Simulator, bật **Noise Generator** bắn liên tục `0x14` (`tds_in` và `tds_out` dao động `±1–2 ppm/giây`).  2\. Theo dõi log `UART0` và `platform.tuya.com Device Logs` trong **5 phút** (`~300` khung UART). | Bộ lọc chặn sạch nhiễu: **0 gói MQTT rác** được đẩy lên Cloud trong 5 phút (tỷ lệ lọc `> 95%`); `Min Free Heap >= 60 KB`, không leak RAM. | 
| **`TC-4.2`** | **Throttling, Batch Coalescing & Inactivity Trailing Flush** | 1\. Tăng dần `tds_out` (`+5 ppm` mỗi 2 giây) và tăng `water_total` (`+1 L` mỗi 10 giây) trong 2 phút.  2\. Ngừng gửi khung `0x14` (kết thúc phiên lọc) sau khi chỉnh `tds_out` lệch thêm `+1 ppm` cuối phiên và đợi 35 giây. | Khi đang lọc: chỉ đẩy tối đa **1 gói gộp Batch (`tds_in`, `tds_out`, `water_total`) mỗi 15–30s**; sau 30 giây ngừng biến động, **Inactivity Trailing Flush** tự chốt đúng giá trị `tds_out` cuối cùng lên Smart Life App. | 
| **`TC-4.3`** | **Urgent Bypass (`< 500 ms`) & Safety Override lặp lại** | 1\. Đang ở giây thứ 2 của cửa sổ chờ Throttling 30s: bấm `child_lock`, chỉnh `temp_level_2 = 60`, `volume_level_2 = 300` trên App và bật lỗi `Bit 1 (e1_water_overflow — E1 tràn nước)` trên Simulator.  2\. Khi máy đã có sẵn `Bit 2 (e2_low_flow — E2 nước yếu)` & `switch_hot = OFF`, bấm bật lại `switch_hot = ON` trên App. | Toàn bộ sự kiện khẩn (`0x11`, `0x13`, `0x15`) xuyên qua bộ lọc trong **`< 500 ms`**; ở bước 2, nhờ `pending_confirm_mask`, ESP32 vẫn Force-Report trả nút `switch_hot` về `OFF` dù `mcu_actual == cloud_reported`. | 
| **`TC-4.4`** | **LAN Control v3.5 (`< 50 ms`, Rút dây WAN)** | 1\. Chỉnh USB Latency Timer = `1 ms` trên driver USB-to-TTL (nếu test trên Windows). Giữ điện thoại & ESP32 chung Wi-Fi 2.4 GHz, **rút dây WAN/Internet** khỏi Router.  2\. Bấm bật/tắt `switch_hot`, chỉnh `ph_power_level = 6`, `temp_level_4 = 90`, `volume_level_4 = 800` và thử Safety Override (`Bit 2 / E2`). | Smart Life vẫn điều khiển 2 chiều mượt qua LAN `AES-128-GCM`, độ trễ xử lý LAN trên ESP32 **`< 50 ms`** (E2E qua PC Simulator `< 150 ms`), Confirm-State trả nút về `OFF` chính xác khi có `Bit 2 (E2)`. | 
| **`TC-4.5`** | **Mất Router Wi-Fi, Tự Phục Hồi & BLE Local *(Tùy chọn trên TuyaOpen)*** | 1\. Tắt nguồn Router Wi-Fi (mất cả WAN và LAN) trong 2 phút, bật Bluetooth trên điện thoại cách ESP32 `1–3 m`.  2\. *(Nếu bản TuyaOpen hỗ trợ BLE Local DP)* thử điều khiển `switch_cold`, `child_lock`, `ph_power_level = 3`.  3\. Bật lại nguồn Router Wi-Fi. | **Bắt buộc:** ESP32 giữ nguyên Wi-Fi NVS, tự nối lại Wi-Fi/Cloud sau khi Router bật lại và đồng bộ đủ Shadow 26 DP. **Tùy chọn (nếu bản TuyaOpen hỗ trợ BLE Local DP):** App kết nối BLE Local `< 10s` và Confirm-State chuẩn. | 

### 4.5. Tiêu Chí PASS (Gate 4 — Mở Khóa Giai Đoạn 5)

| \# | Tiêu chí PASS (Gate 4) | Trạng thái | 
| ----- | ----- | ----- | 
| 1 | `dp_shadow.c` và `dp_filter.c` cấp phát tĩnh trên BSS cho đủ **26 DP**, bảo vệ bằng Mutex ổn định, có `pending_confirm_mask`, **không sửa** `partitions_8mb.csv`, `hal/`, `uart_proto/` hay `pc_mcu_simulator/` (**Zero Breaking Changes**). | `[x]` | 
| 2 | `TC-4.1` & `TC-4.2` **PASS**: Chặn sạch nhiễu TDS `Noise Generator` (`0` gói rác trong 5 phút), Throttling `15–30s`, Batch Coalescing (`dp_obj_t[]`) & Inactivity Trailing Flush chính xác. | `[x]` | 
| 3 | `TC-4.3` **PASS**: Mọi sự kiện khẩn (`switch`, `ph_power_level`, `fault`, `temp_level_1..4`, `volume_level_1..4`, `pp/ro/cto/cbpa_filter_reset`) và phản hồi từ chối lặp lại xuyên bộ lọc và lên App trong **`< 500 ms`**. | `[x]` | 
| 4 | `TC-4.4` & `TC-4.5` **PASS**: LAN Control v3.5 (`AES-128-GCM`) đạt độ trễ nội bộ **`< 50 ms`** (E2E UART2 `1–2 ms` + Safety Override `E2` chuẩn) khi mất Internet; khi tắt Router, ESP32 giữ Wi-Fi NVS, điều khiển mượt qua **`BLE_Local[5]`** và tự reconnect `CLOUD_ONLINE` đầy đủ Shadow khi bật lại Wi-Fi; **RAM vận hành ổn định `74–82 KB` (`>= 60 KB`)** *(lưu ý: `DayMin` thoáng qua lúc burst TLS/BLE ban đầu là `48,704 B`)*. | `[x]` | 

## GIAI ĐOẠN 5 (PHASE 5): GIÁM SÁT LỖI UART, NGOẠI TUYẾN, OTA ESP32 & FACTORY TEST MODE

*(Nội dung chi tiết Checklist, Test Cases & Gate 5 sẽ được triển khai sau khi chốt Review Giai đoạn 4 — dùng `TUYA_EVENT_UPGRADE_NOTIFY` + `tkl_ota` + `firmware_key` cho OTA ESP32 có Rollback 60s, `tal_wifi_scan_ap()` cho Factory Test `RSSI`, không dùng Heartbeat & không dùng MCU Main OTA)*

## NGHIỆM THU CUỐI GIAI ĐOẠN CÔ LẬP & BÀN GIAO TÍCH HỢP

*(Ma trận Stress Test / Soak Test 24h, Interface Contract bàn giao đội Main MCU & OEM App, và Checklist bảo mật sản xuất Post-R&D sẽ được hoàn thiện sau Phase 5)*