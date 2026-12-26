# ĐẶC TẢ GIAO THỨC UART GIỮA ESP32 VÀ MAIN MCU (KHUNG CỐ ĐỊNH 9 BYTE)

- **Phiên bản tài liệu:** `v1.0 — Protocol Baseline (Synced with Plan v2.0 — TuyaOpen)`
- **Phạm vi áp dụng:** Hợp đồng giao tiếp duy nhất (**Single Source of Truth / ICD**) giữa **ESP32-WROOM-32E-N8 (IoT Co-Processor)** và **Main MCU (Bo công suất máy lọc nước RO làm nóng nhanh & ion kiềm)**.
- **Đối tượng sử dụng:** Kỹ sư Firmware **ESP32 (TuyaOpen / TuyaOS)** và Kỹ sư Firmware **Main MCU (STM32 / GD32 / Nuvoton / ...)**.
- **Nguyên tắc thiết kế cốt lõi:**
  1. **Khung cố định duy nhất 9 byte** (`0xA0 ... 0xAF`) cho cả 2 chiều — không độ dài biến thiên, không TLV, không JSON.
  2. **Không dùng Heartbeat định kỳ** và **không dùng MCU Main OTA** — tối giản tối đa tải UART và code cho Main MCU.
  3. **Confirm-State & Safety Override:** Main MCU luôn giữ quyền phủ quyết an toàn; ESP32 tuyệt đối không tự xác nhận trạng thái giả lên App trước khi nhận khung phản hồi thật từ Main MCU.
  4. **Độc lập ngoại vi IoT:** LED trạng thái mạng nối trực tiếp `GPIO2` trên ESP32; lịch `eco_schedule` (`DP 104`) lưu và tự chạy trên ESP32 (tới giờ chỉ bắn lệnh `0x12` xuống Main MCU).

---

## 📑 Mục Lục

- [1. Lớp Vật Lý & Đấu Nối Phần Cứng](#1-lớp-vật-lý--đấu-nối-phần-cứng)
- [2. Cấu Trúc Khung Cố Định 9 Byte & Checksum](#2-cấu-trúc-khung-cố-định-9-byte--checksum)
- [3. Tập Lệnh Chiều ESP32 $\rightarrow$ Main MCU (`DIR = 0x02`)](#3-tập-lệnh-chiều-esp32--main-mcu-dir--0x02)
- [4. Tập Lệnh Chiều Main MCU $\rightarrow$ ESP32 (`DIR = 0x01`)](#4-tập-lệnh-chiều-main-mcu--esp32-dir--0x01)
- [5. Quy Tắc Vận Hành, Timing & Xử Lý Lỗi](#5-quy-tắc-vận-hành-timing--xử-lý-lỗi)
- [6. Bộ Vector Kiểm Thử Chuẩn (Golden Test Vectors)](#6-bộ-vector-kiểm-thử-chuẩn-golden-test-vectors)
- [7. Phụ Lục — Bảng Ánh Xạ Nhanh 26 DP Tuya $\leftrightarrow$ UART 9 Byte](#7-phụ-lục--bảng-ánh-xạ-nhanh-26-dp-tuya--uart-9-byte)

---

## 1. Lớp Vật Lý & Đấu Nối Phần Cứng

| Tham số | Giá trị chuẩn | Ghi chú |
| :--- | :--- | :--- |
| **Tốc độ Baud** | **`115200 bps`** | Sai số xung clock cho phép `< ±2%` |
| **Định dạng khung UART** | **`8-N-1`** | 8 bit dữ liệu, không Parity, 1 Stop bit, không Flow Control |
| **Mức điện áp logic** | **`3.3V CMOS/TTL`** | **Cấm** đưa mức 5V trực tiếp vào `GPIO21`/`GPIO22` của ESP32 (nếu Main MCU chạy 5V bắt buộc qua mạch dịch mức) |
| **Thời gian truyền 1 khung 9 byte** | **`~0.78 ms`** | `9 byte × 10 bit / 115200 bps` — truyền trọn 6 nhóm đồng bộ chỉ mất `~4.7 ms` |
| **Thứ tự byte đa-byte** | **Big-Endian (MSB trước)** | Áp dụng cho mọi trường 16-bit (`fault`, `tds_in`, `tds_out`, `water_total`) |

### Sơ đồ đấu nối chân chuẩn
| Tín hiệu | ESP32-WROOM-32E-N8 (`UART2`) | Main MCU (Bo công suất) | Ghi chú phần cứng |
| :--- | :--- | :--- | :--- |
| **ESP32 TX $\rightarrow$ MCU RX** | `GPIO21` (`UART2_TX`) | `UART_RX` | Khuyến nghị gắn trở nối tiếp `100–330 Ω` chống nhiễu |
| **MCU TX $\rightarrow$ ESP32 RX** | `GPIO22` (`UART2_RX`) | `UART_TX` | Khuyến nghị gắn trở nối tiếp `100–330 Ω` chống nhiễu |
| **Mass chung** | `GND` | `GND` | Bắt buộc nối chung điểm tham chiếu đất |

---

## 2. Cấu Trúc Khung Cố Định 9 Byte & Checksum

Mọi gói tin trao đổi 2 chiều đều tuân thủ duy nhất một cấu trúc **9 byte**:

```text
+--------+--------+--------+------+------+------+------+--------------------+--------+
| Byte 0 | Byte 1 | Byte 2 | B3   | B4   | B5   | B6   | Byte 7             | Byte 8 |
+--------+--------+--------+------+------+------+------+--------------------+--------+
|  0xA0  |  DIR   |  CMD   |  D0  |  D1  |  D2  |  D3  | CHK = Sum(B1..B6)  |  0xAF  |
| Header | Hướng  | Mã lệnh|      Payload 4 byte       |       & 0xFF       |  Tail  |
+--------+--------+--------+------+------+------+------+--------------------+--------+
```

| Trường | Vị trí | Giá trị / Quy ước |
| :--- | :--- | :--- |
| **`Header`** | `Byte 0` | Cố định **`0xA0`** |
| **`DIR`** | `Byte 1` | **`0x01`** = Main MCU $\rightarrow$ ESP32 \| **`0x02`** = ESP32 $\rightarrow$ Main MCU |
| **`CMD`** | `Byte 2` | Mã lệnh / Mã nhóm dữ liệu (chi tiết ở Mục 3 & Mục 4) |
| **`D0..D3`** | `Byte 3..6` | 4 byte dữ liệu payload (byte không dùng điền **`0x00`**) |
| **`CHK`** | `Byte 7` | Tổng cộng dồn 6 byte từ `DIR` đến `D3`, lấy 8 bit thấp: `(DIR + CMD + D0 + D1 + D2 + D3) & 0xFF` |
| **`Tail`** | `Byte 8` | Cố định **`0xAF`** |

### Hàm tính Checksum & Quy tắc Parser Resync (C chuẩn cho cả 2 bên)

```c
#define UART_FRAME_LEN   9
#define UART_HDR_BYTE    0xA0
#define UART_TAIL_BYTE   0xAF
#define UART_DIR_MCU2ESP 0x01
#define UART_DIR_ESP2MCU 0x02

static inline uint8_t uart_calc_chk(const uint8_t f[UART_FRAME_LEN]) {
    uint16_t sum = (uint16_t)f[1] + f[2] + f[3] + f[4] + f[5] + f[6];
    return (uint8_t)(sum & 0xFF);
}
```

**Quy tắc bắt khung & tự phục hồi khi nhiễu (Resync):**
1. Đọc dữ liệu vào Ring-Buffer (không blocking trong ISR).
2. Khi trong buffer có ít nhất 9 byte: kiểm tra `buf[0] == 0xA0`. Nếu khác `0xA0`, bỏ 1 byte đầu và lặp lại.
3. Khi `buf[0] == 0xA0` và đủ 9 byte, kiểm tra đồng thời **4 điều kiện**:
   - `buf[1]` đúng chiều `DIR` mong đợi (`0x01` trên ESP32; `0x02` trên Main MCU).
   - `buf[2]` (`CMD`) thuộc tập lệnh hợp lệ của chiều đó (`{0x11, 0x13, 0x14, 0x15, 0x16, 0x17, 0x21}` trên ESP32; `{0x12, 0x22}` trên Main MCU).
   - `buf[8] == 0xAF`.
   - `buf[7] == uart_calc_chk(buf)`.
4. Nếu **đạt cả 4 điều kiện** $\rightarrow$ chấp nhận khung và dịch con trỏ đọc đi **9 byte**. Nếu **sai bất kỳ điều kiện nào** $\rightarrow$ chỉ bỏ **1 byte** (`0xA0` giả) để trượt resync tìm khung hợp lệ kế tiếp.

---

## 3. Tập Lệnh Chiều ESP32 $\rightarrow$ Main MCU (`DIR = 0x02`)

### 3.1. Lệnh `0x12` — Điều Khiển & Cài Đặt Chức Năng (`Control`)

ESP32 gửi `0x12` khi người dùng thao tác trên App Smart Life (qua Cloud / LAN / BLE) hoặc khi bộ lịch `eco_schedule` nội bộ trên ESP32 đến giờ bật/tắt.

| `D0` (Sub-CMD) | Chức năng | `D1` | `D2` | `D3` | Dải hợp lệ & Quy ước | DP Tuya | Khung Main MCU phải phản hồi |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| **`0x01`** | Bật/tắt nước nóng | `0x00`: OFF<br>`0x01`: ON | `0x00` | `0x00` | Chỉ nhận `0` hoặc `1` *(chịu Safety Override)* | `DP 101` (`switch_1` / `switch_hot`) | **`0x11`** |
| **`0x02`** | Bật/tắt nước lạnh | `0x00`: OFF<br>`0x01`: ON | `0x00` | `0x00` | Chỉ nhận `0` hoặc `1` | `DP 21` (`switch` / `switch_cold`) | **`0x11`** |
| **`0x03`** | Khóa an toàn trẻ em | `0x00`: OFF<br>`0x01`: ON | `0x00` | `0x00` | Chỉ nhận `0` hoặc `1` | `DP 15` (`child_lock`) | **`0x11`** |
| **`0x04`** | Sục rửa màng RO | `0x00`: OFF<br>`0x01`: ON | `0x00` | `0x00` | Chỉ nhận `0` hoặc `1` | `DP 30` (`auto_clean` / `wash`) | **`0x11`** |
| **`0x05`** | **Cài mức nhiệt nóng nhanh** | `0x01..0x04`<br>*(Cấp 1–4)* | `40..95`<br>*(`0x28..0x5F`)* | `0x00` | `40 <= D2 <= 95` và **`D2 % 5 == 0`** (`°C`)<br>Mặc định: `45 / 55 / 75 / 95 °C` | `DP 105–108`<br>(`temp_level_1..4`) | **`0x13`** |
| **`0x06`** | **Cài cấp công suất pH** | `0x01..0x06`<br>*(Level 1–6)* | `0x00` | `0x00` | `1 <= D1 <= 6` *(mặc định: **`4`**)* | `DP 102`<br>(`ph_power_level`) | **`0x11`** |
| **`0x07`** | **Reset tuổi thọ lõi lọc** | `0x01..0x04`<br>*(Lõi 1–4)* | `0x00` | `0x00` | `1`: Sơ cấp, `2`: RO, `3`: Chức năng, `4`: Tạo khoáng<br>*(ESP32 ánh xạ `DP 19->1, 17->2, 18->3, 20->4`)* | `DP 19, 17, 18, 20`<br>(`pp/ro/cto/cbpa_filter_reset`) | **`0x16`** |
| **`0x08`** | **Cài mức lưu lượng nóng nhanh** | `0x01..0x04`<br>*(Cấp 1–4)* | `15..100`<br>*(`0x0F..0x64`)* | `0x00` | Mã hóa **`× 10 mL`** (`D2 = mL / 10`)<br>`15 <= D2 <= 100` và **`D2 % 5 == 0`** (`150–1000 mL`, bước `50 mL`)<br>Mặc định: `150 / 250 / 500 / 1000 mL` | `DP 109–112`<br>(`volume_level_1..4`) | **`0x15`** |

### 3.2. Lệnh `0x22` — Đồng Bộ Khởi Tạo & Xác Nhận Reset Wi-Fi (`Query / ACK`)

| `D0` | Ý nghĩa | `D1..D3` | Hành động bắt buộc của Main MCU |
| :--- | :--- | :--- | :--- |
| **`0x00`** | **Hỏi đồng bộ toàn bộ 6 nhóm trạng thái** *(ESP32 gửi 1 lần khi boot / vừa kết nối Cloud)* | `0x00 0x00 0x00` | Main MCU trả lần lượt đủ **6 khung 9 byte**: `0x11`, `0x13`, `0x14`, `0x15`, `0x16`, `0x17`. |
| **`0x21`** | **ACK xác nhận đã nhận lệnh Reset Wi-Fi `0x21`** | `0x00 0x00 0x00` | Main MCU dừng gửi lặp lại lệnh `0x21` (nếu có) và xác nhận ESP32 đã vào chế độ ghép nối. |

> [!NOTE]
> Giao thức **không dùng Heartbeat định kỳ**. Đường truyền UART ở trạng thái nghỉ khi không có thao tác điều khiển hoặc thay đổi dữ liệu.

---

## 4. Tập Lệnh Chiều Main MCU $\rightarrow$ ESP32 (`DIR = 0x01`)

### 4.1. Bảng Tổng Quan 6 Nhóm Trạng Thái & Lệnh Reset Wi-Fi

| Mã `CMD` | Nhóm dữ liệu & Tần suất phát | `D0` | `D1` | `D2` | `D3` |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **`0x11`** | **Nhóm 1: Trạng thái, Cấp pH & Lỗi**<br>*(Gửi TỨC THỜI khi đổi công tắc / đổi pH / Safety Override / có lỗi / trả lời `0x12`, `0x22`)* | **`FLAGS`** *(Bitmask 8-bit, xem mục 4.2)* | **`ph_power_level`** (`1..6`, mặc định `4`) | **`fault` High Byte** *(16-bit BE, xem mục 4.3)* | **`fault` Low Byte** *(`Bit 0..7`)* |
| **`0x13`** | **Nhóm 2: Cài đặt 4 mức nhiệt nóng nhanh**<br>*(Chỉ gửi khi đổi cài đặt hoặc trả lời `0x12 D0=0x05`, `0x22`)* | `temp_level_1` (`40–95`, mặc định `45`) | `temp_level_2` (`40–95`, mặc định `55`) | `temp_level_3` (`40–95`, mặc định `75`) | `temp_level_4` (`40–95`, mặc định `95`) |
| **`0x14`** | **Nhóm 3: Chất lượng nước TDS**<br>*(Chỉ gửi khi đang lọc — khuyến nghị `1–2s/lần` hoặc trả lời `0x22`)* | `tds_in` High Byte *(0–2000 ppm)* | `tds_in` Low Byte | `tds_out` High Byte *(0–1000 ppm)* | `tds_out` Low Byte |
| **`0x15`** | **Nhóm 4: Cài đặt 4 mức lưu lượng nóng nhanh**<br>*(Chỉ gửi khi đổi cài đặt hoặc trả lời `0x12 D0=0x08`, `0x22`)* | `vol_level_1` (`15–100` $\times 10\text{ mL}$, mặc định `15`) | `vol_level_2` (`15–100` $\times 10\text{ mL}$, mặc định `25`) | `vol_level_3` (`15–100` $\times 10\text{ mL}$, mặc định `50`) | `vol_level_4` (`15–100` $\times 10\text{ mL}$, mặc định `100`) |
| **`0x16`** | **Nhóm 5: Tuổi thọ 4 tầng lõi lọc**<br>*(Gửi khi giảm `>= 1%`, sau lệnh reset `0x12 D0=0x07`, hoặc trả lời `0x22`)* | `filter_life_1` Sơ cấp (`0–100%`) | `filter_life_2` RO (`0–100%`) | `filter_life_3` Chức năng (`0–100%`) | `filter_life_4` Tạo khoáng (`0–100%`) |
| **`0x17`** | **Nhóm 6: Tổng lượng nước tích lũy**<br>*(Gửi khi tăng `>= 1 L` hoặc trả lời `0x22`)* | `water_total` High Byte *(0–65535 L)* | `water_total` Low Byte | `0x00` *(dự phòng)* | `0x00` *(dự phòng)* |
| **`0x21`** | **Yêu cầu Reset Wi-Fi**<br>*(Khi nhấn giữ nút cứng Wi-Fi 5s trên mặt máy)* | `0x00`: BLE Pairing<br>`0x01`: AP Mode | `0x00` | `0x00` | `0x00` |

### 4.2. Chi Tiết Byte `FLAGS` (`0x11` — `D0`)

| Bit | Mặt nạ (Mask) | Ý nghĩa | DP Tuya |
| :--- | :--- | :--- | :--- |
| `Bit 0` | `0x01` | `switch_hot` (`0`: OFF, `1`: ON) | `DP 101` (`switch_1`) |
| `Bit 1` | `0x02` | `switch_cold` (`0`: OFF, `1`: ON) | `DP 21` (`switch`) |
| `Bit 2` | `0x04` | `child_lock` (`0`: OFF, `1`: ON) | `DP 15` (`child_lock`) |
| `Bit 3` | `0x08` | `wash` (`0`: OFF, `1`: Đang sục rửa RO) | `DP 30` (`auto_clean`) |
| `Bit 4..7` | `0xF0` | Dự phòng (Main MCU luôn điền `0`) | — |

### 4.3. Chi Tiết Bitmap Lỗi `fault` 16-bit (`0x11` — `D2` High Byte, `D3` Low Byte)

Giá trị 16-bit được giải mã bằng `fault = ((uint16_t)D2 << 8) | D3`. Mỗi bit là một cờ độc lập (`1` = đang lỗi, `0` = bình thường), cho phép báo đồng thời nhiều lỗi không ghi đè nhau:

| Bit | Giá trị Hex | Mã lỗi (`DP 23`) | Mô tả | Bên chịu trách nhiệm đặt cờ |
| :--- | :--- | :--- | :--- | :--- |
| `Bit 0` | `0x0001` | `e0_board_comm` | **E0:** Lỗi kết nối giữa 2 board | **Main MCU** |
| `Bit 1` | `0x0002` | `e1_water_overflow` | **E1:** Lỗi tràn nước (nước tràn qua 2 phím cảm ứng cùng lúc) | **Main MCU** |
| `Bit 2` | `0x0004` | `e2_low_flow` | **E2:** Lỗi nước yếu (lưu lượng nước `<= 350 ml`) | **Main MCU** |
| `Bit 3` | `0x0008` | `e3_temp_sensor` | **E3:** Lỗi cảm biến nhiệt độ đầu vào/ra | **Main MCU** |
| `Bit 4` | `0x0010` | `e4_no_heating` | **E4:** Lỗi không làm nóng | **Main MCU** |
| `Bit 5` | `0x0020` | `e5_overheat_steam` | **E5:** Lỗi quá nhiệt, phì hơi | **Main MCU** |
| `Bit 6` | `0x0040` | `e6_electro_short` | **E6:** Lỗi ngắn mạch bộ điện phân | **Main MCU** |
| `Bit 7` | `0x0080` | `e7_electro_open` | **E7:** Lỗi hở mạch bộ điện phân | **Main MCU** |
| `Bit 8` | `0x0100` | `mcu_comm_lost` | Mất giao tiếp UART với Main MCU *(Main MCU luôn gửi `0`; ESP32 tự bật khi Retry `0x12`/`0x22` thất bại 3 lần và tự xóa khi nhận lại khung hợp lệ)* | **ESP32 tự tổng hợp** |
| `Bit 9..15` | `0x0200..0x8000` | *(Dự phòng)* | Dành sẵn cho mở rộng lỗi phần cứng sau này (mặc định `0`) | Main MCU |

### 4.4. Quy Ước Mã Hóa Giá Trị Đặc Biệt
- **4 mức nhiệt nóng nhanh (`0x13` & `0x12 D0=0x05`):** Đơn vị `°C` nguyên trực tiếp (`40..95`, bước `5`). Giá trị ngoài `[40, 95]` hoặc không chia hết `5` bị coi là không hợp lệ.
- **4 mức lưu lượng nóng nhanh (`0x15` & `0x12 D0=0x08`):** Quy đổi **`val_uart = mL / 10`** (`15..100`, bước `5`, tương ứng `150..1000 mL`, bước `50 mL`). Ví dụ: `150 mL = 15 (0x0F)`, `250 mL = 25 (0x19)`, `500 mL = 50 (0x32)`, `1000 mL = 100 (0x64)`. Giá trị ngoài `[15, 100]` hoặc không chia hết `5` bị coi là không hợp lệ.
- **Tổng lượng nước (`0x17`):** `water_total = ((uint16_t)D0 << 8) | D1` (Lít, `0..65535 L`). Khi đạt `65535 L` giữ bão hòa (`65535`), **không tràn vòng về `0`**.

---

## 5. Quy Tắc Vận Hành, Timing & Xử Lý Lỗi

### 5.1. Luồng Đồng Bộ Khi Khởi Động / ESP32 Online (`0x22 D0=0x00`)
```text
ESP32                                               Main MCU
  │ ─── 0x22 (D0=0x00) [Query All 6 Groups] ──────► │
  │ ◄── 0x11 (FLAGS, ph_power_level, fault) ─────── │  (Khuyến nghị cách nhau 50–100 ms)
  │ ◄── 0x13 (temp_level_1..4) ──────────────────── │
  │ ◄── 0x14 (tds_in, tds_out) ──────────────────── │
  │ ◄── 0x15 (vol_level_1..4) ───────────────────── │
  │ ◄── 0x16 (filter_life_1..4) ─────────────────── │
  │ ◄── 0x17 (water_total) ──────────────────────── │
```

### 5.2. Luồng Điều Khiển Confirm-State, Safety Override & Retry (`0x12`)
```text
ESP32                                               Main MCU
  │ ─── 0x12 (VD: bật nước nóng D0=0x01, D1=0x01) ► │
  │                                                 ├─ Kiểm tra an toàn & dải tham số:
  │                                                 │  • Nếu OK: Thực thi & cập nhật trạng thái mới
  │                                                 │  • Nếu LỖI (Bit 0..5: E0–E5 hoặc sai Min/Max/Step):
  │                                                 │    TỪ CHỐI thực thi, giữ nguyên trạng thái cũ
  │ ◄── Khung xác nhận thật (0x11/0x13/0x15/0x16) ─ │  (Bắt buộc phản hồi trong < 200 ms)
  │
  ├─ Nếu nhận được khung xác nhận: ESP32 đẩy ngay trạng thái THẬT lên App (< 500 ms)
  └─ Nếu sau 500 ms không có phản hồi: ESP32 Retry tối đa 3 lần
       └─ Hết 3 lần vẫn im lặng -> Fail-Fast: trả UI App về Shadow cũ + bật Bit 8 (mcu_comm_lost)
```

### 5.3. Luồng Reset Wi-Fi Từ Phím Cứng Mặt Máy (`0x21` $\leftrightarrow$ `0x22 D0=0x21`)
```text
ESP32                                               Main MCU (Giữ nút Wi-Fi 5s)
  │ ◄── 0x21 (D0=0x00 BLE hoặc D0=0x01 AP) ──────── │
  │ ─── 0x22 (D0=0x21) [ACK Reset Wi-Fi] ─────────► │  (Nếu chưa thấy ACK, Main MCU lặp lại tối đa
  │     (ESP32 xóa Wi-Fi cũ, nháy LED GPIO2)        │   3 lần, mỗi lần cách 300 ms)
```

### 5.4. Bảng Hằng Số Timing & Bộ Đệm Bắt Buộc (Timing Contract)

| Tham số | Giá trị quy định | Áp dụng cho |
| :--- | :--- | :--- |
| Thời gian phản hồi tối đa của Main MCU sau khi nhận `0x12` hoặc `0x22` | **`< 200 ms`** | Main MCU |
| Khoảng giãn khuyến nghị giữa 6 khung khi trả lời `0x22 (D0=0x00)` | **`50 – 100 ms`** | Main MCU |
| Tần suất tối đa phát chủ động khung `0x14 (TDS)` khi đang lọc | **`1 – 2 giây / khung`** *(ngừng gửi khi dừng lọc)* | Main MCU |
| Timeout chờ khung xác nhận của lệnh `0x12` | **`500 ms`** | ESP32 |
| Số lần Retry tối đa cho `0x12` (và `0x22 D0=0x00`) | **`3 lần`** *(tổng 1 lần đầu + 3 lần retry)* | ESP32 |
| Thời gian ESP32 đẩy trạng thái thật lên App sau khi nhận `0x11/0x13/0x15/0x16` | **`< 500 ms`** *(Urgent Bypass)* | ESP32 |
| Bộ đệm nhận UART2 trên ESP32 | **HW FIFO `2048 B` + Ring-Buffer tĩnh `512 B`** | ESP32 |

---

## 6. Bộ Vector Kiểm Thử Chuẩn (Golden Test Vectors)

Cả đội **ESP32** và đội **Main MCU** dùng trực tiếp bảng dưới đây để kiểm thử Bit-by-Bit qua công cụ Serial (Hercules / RealTerm / PC Simulator):

| \# | Kịch bản kiểm thử | Chiều | Chuỗi 9 Byte Hex Chuẩn |
| :--- | :--- | :--- | :--- |
| `1` | Bật nước nóng (`switch_hot = ON`) | ESP $\rightarrow$ MCU | `A0 02 12 01 01 00 00 16 AF` |
| `2` | Cài mức nhiệt nóng nhanh **Cấp 3 = `75°C`** | ESP $\rightarrow$ MCU | `A0 02 12 05 03 4B 00 67 AF` |
| `3` | Cài mức lưu lượng nóng nhanh **Cấp 2 = `250 mL`** (`25 × 10 mL`) | ESP $\rightarrow$ MCU | `A0 02 12 08 02 19 00 37 AF` |
| `4` | Cài cấp công suất pH = **Level `5`** | ESP $\rightarrow$ MCU | `A0 02 12 06 05 00 00 1F AF` |
| `5` | Reset tuổi thọ **Lõi 2 (RO)** | ESP $\rightarrow$ MCU | `A0 02 12 07 02 00 00 1D AF` |
| `6` | Hỏi đồng bộ toàn bộ 6 nhóm (`Query All`) | ESP $\rightarrow$ MCU | `A0 02 22 00 00 00 00 24 AF` |
| `7` | Safety Override từ chối bật nóng do lỗi nước yếu `Bit 2 / E2` (`FLAGS=0x00`, `pH=4`, `fault=0x0004`) | MCU $\rightarrow$ ESP | `A0 01 11 00 04 00 04 1A AF` |
| `8` | Báo 4 mức nhiệt mặc định **`[45, 55, 75, 95 °C]`** | MCU $\rightarrow$ ESP | `A0 01 13 2D 37 4B 5F 22 AF` |
| `9` | Báo TDS: `tds_in = 300 ppm (0x012C)`, `tds_out = 18 ppm (0x0012)` | MCU $\rightarrow$ ESP | `A0 01 14 01 2C 00 12 54 AF` |
| `10` | Báo 4 mức lưu lượng mặc định **`[150, 250, 500, 1000 mL]`** | MCU $\rightarrow$ ESP | `A0 01 15 0F 19 32 64 D4 AF` |
| `11` | Báo 4 tầng lõi lọc: **`[90%, 100%, 85%, 70%]`** | MCU $\rightarrow$ ESP | `A0 01 16 5A 64 55 46 70 AF` |
| `12` | Báo tổng nước lọc: **`water_total = 125 L (0x007D)`** | MCU $\rightarrow$ ESP | `A0 01 17 00 7D 00 00 95 AF` |
| `13` | Yêu cầu Reset Wi-Fi (BLE Pairing) & ACK phản hồi | MCU $\leftrightarrow$ ESP | MCU: `A0 01 21 00 00 00 00 22 AF`<br>ESP: `A0 02 22 21 00 00 00 45 AF` |

---

## 7. Phụ Lục — Bảng Ánh Xạ Nhanh 26 DP Tuya $\leftrightarrow$ UART 9 Byte

*(Dành cho kỹ sư ESP32 khi cài đặt `tuya_dp_adapter.c` và `dp_schema.h`)*

| DP ID | Identifier (`DP Code`) | Quyền | Khung UART chiều lên (MCU $\rightarrow$ ESP) | Lệnh UART chiều xuống (ESP $\rightarrow$ MCU) | Lưu ý ánh xạ / Validate |
| :--- | :--- | :--- | :--- | :--- | :--- |
| `1` | `tds_out` *(Required)* | `RO` | `0x14` (`D2..D3` uint16 BE) | — | `0–1000 ppm`; Deadband `>= 3 ppm`, Throttling `15–30s` |
| `2` | `tds_in` | `RO` | `0x14` (`D0..D1` uint16 BE) | — | `0–2000 ppm`; Deadband `>= 3 ppm`, Throttling `15–30s` |
| `3 / 5 / 4 / 6` | `pp` / `ro` / `cto` / `cbpa_filtertime` | `RO` | `0x16` (`D0..D3`: `0–100%`) | — | **`D0=DP3(L1), D1=DP5(L2), D2=DP4(L3), D3=DP6(L4)`**; Change-Only `>= 1%` |
| `9` | `water_total` | `RO` | `0x17` (`D0..D1` uint16 BE) | — | Bão hòa `65535 L`; Change-Only `>= 1 L` |
| `15` | `child_lock` | `RW` | `0x11` (`D0 Bit 2`) | `0x12` (`D0=0x03, D1=0/1`) | Confirm-State |
| `21` | `switch` *(switch_cold)* | `RW` | `0x11` (`D0 Bit 1`) | `0x12` (`D0=0x02, D1=0/1`) | Confirm-State |
| `23` | `fault` | `RO` | `0x11` (`D2..D3` uint16 BE) | — | `Bit 0..7` = `E0..E7`; `Bit 8` (`mcu_comm_lost`) do ESP32 tự tổng hợp; Urgent Bypass |
| `30` | `auto_clean` *(wash)* | `RW` | `0x11` (`D0 Bit 3`) | `0x12` (`D0=0x04, D1=0/1`) | Confirm-State |
| `101` | `switch_1` *(switch_hot)* | `RW` | `0x11` (`D0 Bit 0`) | `0x12` (`D0=0x01, D1=0/1`) | Confirm-State + Safety Override |
| `102` | `ph_power_level` | `RW` | `0x11` (`D1`: `1..6`) | `0x12` (`D0=0x06, D1=1..6`) | Mặc định `4`; Urgent Bypass |
| `17..20` | `ro/cto/pp/cbpa_filter_reset` | `RW` | Xác nhận qua `0x16` + nhả `false` | `0x12` (`D0=0x07, D1=1..4`) | **`DP 19->1 (PP), 17->2 (RO), 18->3 (CTO), 20->4 (CBPA)`** |
| `104` | `eco_schedule` | `RW` | *(Nội bộ ESP32 — không qua UART)* | Tới giờ tự bắn `0x12` (`D0=0x01/0x02`) | Raw 6B lưu NVS trên ESP32 |
| `105..108` | `temp_level_1..4` | `RW` | `0x13` (`D0..D3`: `40–95`) | `0x12` (`D0=0x05, D1=1..4, D2=40..95`) | `40..95`, bước `5°C`; Urgent Bypass |
| `109..112` | `volume_level_1..4` | `RW` | `0x15` (`D0..D3`: `15–100`) | `0x12` (`D0=0x08, D1=1..4, D2=15..100`) | `150..1000 mL`, bước `50 mL`; **`D2 = mL / 10`** |
