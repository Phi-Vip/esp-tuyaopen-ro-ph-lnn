#pragma once

/**
 * @file tuya_dp_adapter.h
 * @brief Cầu nối ánh xạ 2 chiều 26 DP Tuya <-> 6 nhóm khung 9 byte và vòng lặp `task_dp_engine` (Core 1, Prio 9).
 *
 * Trách nhiệm của module (Phase 3 - Mục 3.C.1..3.C.3):
 *  - Tiếp nhận lệnh DP chiều xuống từ `tuya_net_mgr` (ngữ cảnh Core 0) bằng bản sao giá trị qua Queue
 *    non-blocking (TUYỆT ĐỐI không giữ con trỏ sự kiện của SDK và không chờ ACK UART trên Core 0).
 *  - Validate chặt đầu vào (`temp_level`: 40..95°C bước 5, `volume_level`: 150..1000 mL bước 50,
 *    `ph_power_level`: 1..6, `eco_schedule`: 6 byte) trước khi đánh dấu Confirm-State và đẩy `0x12`.
 *  - Chạy `task_dp_engine` (Core 1, Prio 9, Stack 6 KB) xử lý đồng thời Queue khung 9 byte từ `uart_parser`,
 *    Queue DP chiều xuống, Hook rollback Fail-Fast từ `uart_tx_mgr` và chu kỳ 1s của `eco_scheduler`.
 */

#include <stdbool.h>
#include <stdint.h>

#include "dp_schema.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "tuya_bridge/tuya_net_mgr.h"
#include "tuya_cloud_types.h"
#include "uart_proto/uart_tx_mgr.h"

#ifdef __cplusplus
extern "C" {
#endif

#define TUYA_DP_MCU_RX_QUEUE_LEN        16U
#define TUYA_DP_APP_EVT_QUEUE_LEN       24U

/**
 * @brief Bộ đếm chẩn đoán luồng xử lý DP trên Core 1.
 */
typedef struct {
    uint32_t mcu_frames_processed;  /* Tổng số khung nhóm (0x11, 0x13..0x17) đã ánh xạ lên Cloud */
    uint32_t app_cmds_received;     /* Số lệnh DP chiều xuống đã tiếp nhận vào hàng đợi xử lý  */
    uint32_t app_cmds_rejected;     /* Số lệnh sai miền giá trị/kiểu bị từ chối và hoàn tác      */
    uint32_t cloud_reports_sent;    /* Số lần gọi tuya_iot_dp_obj_report / raw_report thành công */
    uint32_t cloud_report_errors;   /* Số lần báo cáo lên Cloud/LAN trả mã lỗi                   */
    uint32_t fail_fast_rollbacks;   /* Số lần phải hoàn tác UI về Shadow cũ do 0x12 hết Retry    */
} tuya_dp_adapter_stats_t;

/**
 * @brief Khởi tạo `dp_confirm`, `eco_scheduler` và 2 hàng đợi liên luồng cho `task_dp_engine`.
 *
 * Yêu cầu gọi trước `uart_parser_init()` để lấy `tuya_dp_adapter_get_mcu_rx_queue()`.
 */
OPERATE_RET tuya_dp_adapter_init(void);

/**
 * @brief Khởi chạy `task_dp_engine` ghim trên Core 1 (Priority 9, Stack 6 KB).
 */
OPERATE_RET tuya_dp_adapter_start(void);

/**
 * @brief Lấy Queue nhận `mcu_group_frame_t` truyền cho `uart_parser_cfg_t.dp_group_queue`.
 */
QueueHandle_t tuya_dp_adapter_get_mcu_rx_queue(void);

/**
 * @brief Đánh thức `task_dp_engine` ngay lập tức sau khi `uart_parser` đẩy khung mới vào Queue.
 */
void tuya_dp_adapter_wake(void);

/**
 * @brief Rút cạn toàn bộ Queue MCU RX / App CMD và chạy 1 nhịp đồng bộ `task_dp_engine`
 *        (phục vụ vòng lặp task thực tế lẫn Host Unit Test).
 *
 * @param[in] wait_ms Thời gian ngủ chờ Task Notify tối đa (ms); truyền 0 khi chạy Unit Test.
 * @return true nếu có ít nhất 1 sự kiện đã được xử lý trong nhịp này.
 */
bool tuya_dp_adapter_step_once(uint32_t wait_ms);

/**
 * @brief Nhận `TUYA_EVENT_DP_RECEIVE_OBJ` từ Core 0 (`tuya_net_mgr`) và đẩy non-blocking sang Core 1.
 */
void tuya_dp_adapter_on_tuya_obj_rx(const dp_obj_recv_t *dpobj);

/**
 * @brief Nhận `TUYA_EVENT_DP_RECEIVE_RAW` từ Core 0 (`tuya_net_mgr`) cho `DP 104` sang Core 1.
 */
void tuya_dp_adapter_on_tuya_raw_rx(const dp_raw_recv_t *dpraw);

/**
 * @brief Hook nhận thông báo `0x12` thất bại sau 3 lần Retry từ `uart_tx_mgr` để hoàn tác UI lên App.
 *
 * Tương thích trực tiếp chữ ký `uart_tx_fail_cb_t`.
 */
void tuya_dp_adapter_on_ctrl_fail_rollback(const uart_tx_fail_info_t *info);

/**
 * @brief Theo dõi trạng thái mạng để đồng bộ `DP 104 (eco_schedule)` ngay khi lên `CLOUD_ONLINE`.
 */
void tuya_dp_adapter_on_net_state_change(ro_net_state_t new_state);

/**
 * @brief Đọc bản sao bộ đếm thống kê luồng DP.
 */
OPERATE_RET tuya_dp_adapter_get_stats(tuya_dp_adapter_stats_t *out_stats);

/**
 * @brief Lấy TaskHandle_t của `task_dp_engine` phục vụ `task_sys_monitor` đo Stack High Watermark.
 */
TaskHandle_t tuya_dp_adapter_get_task_handle(void);

#ifdef __cplusplus
}
#endif
