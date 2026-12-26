#pragma once

/**
 * @file hal_uart.h
 * @brief Lớp trừu tượng phần cứng UART2 (kết nối ESP32 <-> Main MCU / PC Simulator).
 *
 * Ranh giới kiến trúc: Đây là module duy nhất chạm vào thanh ghi và chân GPIO của UART2;
 * tầng `uart_proto` bên trên chỉ đọc/ghi byte và chờ sự kiện qua Queue.
 */

#include <stddef.h>
#include <stdint.h>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Khởi tạo UART2 (TX=GPIO21, RX=GPIO22, 115200 8-N-1, buffer 2048 B, gắn ISR Event Queue).
 *
 * @return OPRT_OK nếu thành công, mã lỗi nếu cài đặt driver/chân thất bại.
 */
OPERATE_RET hal_uart_init(void);

/**
 * @brief Gỡ driver UART2 và giải phóng tài nguyên bộ đệm/ISR.
 */
OPERATE_RET hal_uart_deinit(void);

/**
 * @brief Đẩy mảng byte thô vào bộ đệm phát phần cứng của UART2.
 *
 * @param[in] data Con trỏ tới mảng byte cần phát (khác NULL).
 * @param[in] len  Số byte cần phát (> 0).
 * @return Số byte đã ghi vào TX buffer (>= 0), hoặc -1 nếu tham số/trạng thái lỗi.
 */
int hal_uart_write(const uint8_t *data, size_t len);

/**
 * @brief Đọc dữ liệu đang có trong bộ đệm nhận của driver UART2.
 *
 * @param[out] buf        Bộ đệm đích chứa dữ liệu đọc ra.
 * @param[in]  max_len    Số byte tối đa cần đọc.
 * @param[in]  timeout_ms Thời gian chờ tối đa bằng ms (truyền 0 để đọc non-blocking).
 * @return Số byte thực tế đọc được (>= 0), hoặc -1 nếu tham số/trạng thái lỗi.
 */
int hal_uart_read(uint8_t *buf, size_t max_len, uint32_t timeout_ms);

/**
 * @brief Lấy FreeRTOS Event Queue do ngắt (ISR) của UART2 đẩy sự kiện lên.
 *
 * @return QueueHandle_t (trả về NULL nếu hal_uart_init() chưa chạy thành công).
 */
QueueHandle_t hal_uart_get_event_queue(void);

/**
 * @brief Truy vấn số byte hiện đang nằm chờ trong bộ đệm RX của driver UART2.
 */
OPERATE_RET hal_uart_get_rx_buffered_len(size_t *out_len);

#ifdef __cplusplus
}
#endif
