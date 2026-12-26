#pragma once

/**
 * @file hal_board.h
 * @brief Lớp HAL cấp bo mạch cho ESP32-WROOM-32E-N8 (LED trạng thái mạng GPIO2 & nút Reset GPIO0).
 */

#include <stdint.h>
#include "tuya_cloud_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Các kiểu hiển thị LED trạng thái mạng trên GPIO2 */
typedef enum {
    HAL_LED_PATTERN_OFF = 0,          /* Mất Wi-Fi hoàn toàn (tắt LED)                        */
    HAL_LED_PATTERN_BLE_PAIR,         /* Chờ ghép nối BLE Auto-Discovery (chớp nhanh 250 ms)  */
    HAL_LED_PATTERN_AP_PAIR,          /* Chờ ghép nối Wi-Fi AP Hotspot (chớp chậm 1500 ms)    */
    HAL_LED_PATTERN_WIFI_NO_CLOUD,    /* Đã có Wi-Fi/LAN nhưng mất Cloud (sáng ngắn báo lỗi)  */
    HAL_LED_PATTERN_CLOUD_ONLINE      /* Đã kết nối Tuya Cloud ổn định (sáng đứng)            */
} hal_led_pattern_t;

typedef void (*hal_board_reset_cb_t)(void);

/**
 * @brief Khởi tạo chân GPIO2 (LED mạng) và GPIO0 (nút nhấn giữ 5s Reset Wi-Fi) kèm timer quét 50 ms.
 *
 * @param[in] reset_cb Callback gọi đúng 1 lần khi nút GPIO0 được giữ mức LOW đủ 5000 ms.
 * @return OPRT_OK nếu thành công, mã lỗi nếu cấu hình GPIO/Timer thất bại.
 */
OPERATE_RET hal_board_init(hal_board_reset_cb_t reset_cb);

/**
 * @brief Đổi kiểu chớp/sáng LED mạng trên GPIO2 (non-blocking, phản hồi thị giác tức thì).
 *
 * @param[in] pattern Mẫu hiển thị LED mong muốn.
 */
void hal_board_set_led_pattern(hal_led_pattern_t pattern);

/**
 * @brief Lấy mẫu hiển thị LED mạng đang kích hoạt hiện tại.
 */
hal_led_pattern_t hal_board_get_led_pattern(void);

#ifdef __cplusplus
}
#endif
