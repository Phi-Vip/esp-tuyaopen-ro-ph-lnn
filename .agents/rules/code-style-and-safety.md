---
trigger: always_on
description: Quy chuẩn Coding Style, an toàn bộ nhớ Stack/SRAM cấp độ hàm cho C (ESP32 TuyaOpen/FreeRTOS) và Python (PC Simulator).
---

# Quy Chuẩn Mã Nguồn & An Toàn Runtime (`C` & `Python`)

Quy tắc này kiểm soát chất lượng mã nguồn ở **cấp độ hàm và file** (không lặp lại đặc tả kiến trúc/giao thức trong `docs/`).

## 1. An Toàn Stack & Tối Ưu 520 KB SRAM (Firmware C99/C11)

- **Cấm VLA & `alloca()`:** Tuyệt đối không sử dụng mảng có kích thước biến thiên lúc chạy (Variable-Length Arrays) hoặc `alloca()` trong bất kỳ hàm C nào.
- **Giới hạn Stack Frame mỗi hàm:** Các task trên Core 1 có stack cố định nhỏ (`3–6 KB`), do đó không khai báo mảng/struct cục bộ `> 256 byte` trên stack hàm. Bộ đệm lớn hơn phải đặt tĩnh trên BSS (`static`) hoặc truyền qua con trỏ; tổng biến cục bộ của một hàm giữ gọn `< 512 byte`.
- **Đặt hằng số vào Flash (`.rodata`):** Mọi bảng tra cứu, chuỗi ký tự cố định, cấu hình mặc định phải khai báo `static const` để nằm trên SPI Flash, tránh tiêu tốn 520 KB SRAM nội.
- **Không cấp phát động lặp lại trên đường nóng:** Tránh `malloc`/`free`/`calloc` trong vòng lặp nhận UART, xử lý gói 9 byte hoặc bộ lọc DP định kỳ để ngăn phân mảnh Heap dài hạn.
- **Đóng kín phạm vi (Internal Linkage):** Mọi hàm và biến toàn cục chỉ dùng nội bộ trong một file `.c` bắt buộc khai báo `static`.

## 2. Kiểm Soát Lỗi Tường Minh & An Toàn Bộ Đệm (C)

- **Không bỏ qua mã lỗi:** Bắt buộc kiểm tra giá trị trả về của mọi API TuyaOpen (`OPERATE_RET rt != OPRT_OK`), ESP-IDF (`esp_err_t err != ESP_OK`) và FreeRTOS (`xQueueSend`, `xQueueReceive`, `xSemaphoreTake != pdTRUE`). Xử lý fail-fast + ghi log rõ nguyên nhân khi thất bại.
- **Hợp đồng con trỏ & chiều dài:** Mọi hàm nhận con trỏ mảng/buffer phải đi kèm tham số kích thước (`size_t len` hoặc kích thước cố định đã định nghĩa qua macro như `UART_FRAME_LEN`) và kiểm tra `NULL` / tràn biên trước khi truy xuất.
- **Kiểu số nguyên rõ độ rộng:** Luôn dùng kiểu chuẩn trong `<stdint.h>` và `<stdbool.h>` (`uint8_t`, `uint16_t`, `uint32_t`, `bool`) cho khung giao thức, bitmask và thanh ghi trạng thái; không dùng `int`/`short`/`char` không rõ dấu cho dữ liệu nhị phân.

## 3. Quy Ước Đặt Tên, Header & Logging (Firmware ESP32)

- **Tiền tố theo Module:** Tên hàm/struct public phải mang tiền tố của module sở hữu:
  - `hal_board_*`, `hal_uart_*`
  - `uart_parser_*`, `uart_tx_*`
  - `dp_shadow_*`, `dp_filter_*`, `dp_confirm_*`, `eco_sched_*`
  - `tuya_net_*`, `tuya_dp_*`, `tuya_time_*`
  - `uart_mon_*`, `offline_buf_*`, `fac_test_*`
- **Header tự chứa (Self-Contained Headers):** Mọi file `.h` phải có `#pragma once` (hoặc `#ifndef` guard đồng nhất), tự `#include` đủ các kiểu dữ liệu mà nó sử dụng và bọc `extern "C"` nếu có khả năng liên kết C++.
- **Logging có phân cấp:** Sử dụng macro log phân cấp của TuyaOpen (`PR_ERR`, `PR_WARN`, `PR_NOTICE`, `PR_DEBUG` từ `tal_log.h`) hoặc `ESP_LOGx(TAG, ...)`, tuyệt đối không dùng `printf()` thô trong code module để có thể tắt gọn log debug ở bản Production.
- **Kỷ luật Format:** Format nhất quán 4 spaces, không dùng tab trộn lẫn, chỉ format những vùng/file thực sự chạm tới trong task.

## 4. Quy Chuẩn Python 3.10+ (`tools/pc_mcu_simulator/`)

- **Type Hints & Cấu trúc dữ liệu:** Toàn bộ hàm public trong `serial_protocol.py`, `frame_codec.py`, `virtual_purifier.py` bắt buộc có Type Hints đầy đủ (`bytes`, `int`, `dataclass` hoặc `Enum`), không truyền dict tự do không định kiểu cho khung 9 byte.
- **Tách luồng UI & Serial I/O:** Thread đọc/ghi cổng COM (`pyserial`) tuyệt đối không cập nhật trực tiếp widget `tkinter`; mọi gói tin và trạng thái gửi lên giao diện phải đi qua `queue.Queue` thread-safe và được `root.after(...)` tiêu thụ trên main thread để GUI không treo hoặc crash khi truyền liên tục.
- **Khả năng kiểm thử độc lập (Headless Testable):** `serial_protocol.py`, `frame_codec.py` và `virtual_purifier.py` không được `import tkinter`, đảm bảo `pytest` chạy tự động 100% trên môi trường CLI không màn hình.
