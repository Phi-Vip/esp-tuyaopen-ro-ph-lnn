---
name: uart-protocol-verify
description: >-
  Use this skill when implementing, modifying, debugging, or unit-testing the
  9-byte fixed UART protocol (`0xA0...0xAF`) in either `firmware_esp32/src/uart_proto/`
  or `tools/pc_mcu_simulator/`, or verifying checksums and Golden Test Vectors.
---

# Quy Trình Kiểm Chứng Giao Thức UART Cố Định 9 Byte

Sử dụng quy trình này mỗi khi viết hoặc chỉnh sửa code liên quan đến đóng gói, giải mã hoặc giả lập khung UART 9 byte.

## Bước 1: Đối Chiếu Nguồn Sự Thật Duy Nhất
Đọc [ĐẶC TẢ GIAO THỨC UART ESP32 - MAIN MCU.md](../../../docs/%C4%90%E1%BA%B6C%20T%E1%BA%A2%20GIAO%20TH%E1%BB%A8C%20UART%20ESP32%20-%20MAIN%20MCU.md) để kiểm tra chính xác:
- Khung 9 byte: `[0xA0] [DIR] [CMD] [D0] [D1] [D2] [D3] [CHK] [0xAF]`.
- Công thức: `CHK = (DIR + CMD + D0 + D1 + D2 + D3) & 0xFF`.
- Thứ tự byte đa-byte: **Big-Endian (MSB trước)** cho `fault`, `tds_in`, `tds_out`, `water_total`.

## Bước 2: Rà Soát Các Điểm Dễ Sai Logic (Critical Checklist)
1. **Resync 4 điều kiện:** Parser chỉ chấp nhận khung khi đồng thời đúng `0xA0`, `DIR`, `CMD` thuộc danh sách hợp lệ (`{0x11, 0x13–0x17, 0x21}` hoặc `{0x12, 0x22}`), `0xAF` và `CHK`. Khi sai chỉ trượt **1 byte**.
2. **Quy đổi & Validate tham số:**
   - `0x12 D0=0x05` & `0x13`: `40 <= temp <= 95` và `temp % 5 == 0` (`°C`).
   - `0x12 D0=0x08` & `0x15`: `val_uart = mL / 10` (`15..100`, bước `5` $\leftrightarrow$ `150..1000 mL`, bước `50 mL`).
   - `0x12 D0=0x06` & `0x11 D1`: `ph_power_level` trong `1..6` (mặc định `4`).
   - `0x12 D0=0x07`: `DP 19 (pp_filter_reset) -> D1=0x01`, `DP 17 (ro_filter_reset) -> 0x02`, `DP 18 (cto_filter_reset) -> 0x03`, `DP 20 (cbpa_filter_reset) -> 0x04`.
   - `0x11 D2..D3`: `Bit 0..7 = E0..E7`; `Bit 8 (mcu_comm_lost = 0x0100)` do ESP32 tự tổng hợp khi Retry fail-fast, không phụ thuộc Main MCU.
3. **Timing Contract:** Main MCU phản hồi `< 200 ms`, giãn cách 6 khung trả lời `0x22 (D0=0x00)` là `50–100 ms`, ESP32 timeout `500 ms` + Retry tối đa 3 lần, **không có Heartbeat**.

## Bước 3: Chạy Kiểm Thử Tự Động Với 13 Golden Test Vectors
1. Nếu đang làm việc với `tools/pc_mcu_simulator/`, chạy bộ Unit Test:
   ```powershell
   pytest tools/pc_mcu_simulator/tests/test_simulator.py -v
   ```
2. Xác nhận toàn bộ 13 kịch bản (14 chuỗi Hex 9 byte) ở Mục 6 của tài liệu đặc tả UART đều khớp **bit-by-bit** cả chiều Encode và Decode, kèm các test case nhiễu `0xA0` giả, cắt mảnh khung, sai Checksum và Safety Override.
